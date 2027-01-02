// Wine under fsync closes a wrong descriptor when a thread that made an alertable wait ends (LAB.md).
//   x86_64-w64-mingw32-g++ -O1 -static alertable.cpp -o al.exe ;  al.exe 0|1   (1: the short threads wait alertably)
// 40 workers wait and call the server; 1,200 short threads make one wait and end. Each round holds one more
// event, so the short threads' fsync slot numbers sweep across the workers' descriptor numbers.
// Counts workers that never finish. Without /dev/ntsync (fsync) only.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
static bool alertable;
static volatile LONG alive;
DWORD WINAPI brief(void* e) { WaitForSingleObjectEx(e, 0, alertable); WaitForSingleObjectEx(e, 1, alertable); return 0; }
DWORD WINAPI worker(void*) {
  InterlockedIncrement(&alive);
  for (int i = 0; i < 200; i++) { HANDLE e = CreateEventW(0, 1, 0, 0); WaitForSingleObject(e, 50); CloseHandle(e); }
  InterlockedDecrement(&alive);
  return 0;
}
int main(int c, char** v) {
  alertable = c > 1 && atoi(v[1]);
  setvbuf(stdout, 0, _IONBF, 0);
  char dir[MAX_PATH], b;
  GetSystemDirectoryA(dir, MAX_PATH); lstrcatA(dir, "\\kernel32.dll");
  DWORD n;
  // Fill the descriptor numbers below: a duplicated handle takes a descriptor on its first read, but no slot.
  HANDLE f = CreateFileA(dir, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
  for (int i = 0; i < 1100; i++) {
    HANDLE d;
    DuplicateHandle(GetCurrentProcess(), f, GetCurrentProcess(), &d, 0, 0, DUPLICATE_SAME_ACCESS);
    ReadFile(d, &b, 1, &n, 0);
  }
  for (int i = 0; i < 40; i++) CreateThread(0, 0, worker, 0, 0, 0);
  Sleep(300);
  HANDLE e = CreateEventW(0, 1, 0, 0);
  for (int i = 0; i < 1200; i++) {
    CreateEventW(0, 1, 0, 0);
    HANDLE t = CreateThread(0, 0, brief, e, 0, 0);
    WaitForSingleObject(t, 2000); CloseHandle(t);
  }
  Sleep(16000);
  printf("alertable=%d: %ld of 40 workers never finished\n", alertable, alive);
  TerminateProcess(GetCurrentProcess(), 0);
}
