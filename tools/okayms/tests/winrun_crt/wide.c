// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): the wide printf family, compared with Wine.
#include <stdio.h>
#include <wchar.h>
#include <stdarg.h>
extern int __cdecl _snwprintf(wchar_t*, size_t, const wchar_t*, ...);
static int vs(wchar_t* b, size_t n, const wchar_t* f, ...) { va_list ap; va_start(ap, f); int r = _vsnwprintf(b, n, f, ap); va_end(ap); return r; }
int main(void){
  wchar_t b[64]; int n=_snwprintf(b,64,L"[%s][%S][%hs][%c][%C][%5d][%-6.2f][%ls][%x]",L"wide","narrow","h-narrow",L'w','n',42,3.14159,L"ls",255);
  printf("n=%d:",n); for(int i=0;i<n;i++) printf(" %x",b[i]); printf("\n");
  n=_snwprintf(b,4,L"%s",L"abcdef"); printf("short=%d [%.4ls]\n",n,b);
  n=vs(b,64,L"%5s|%-5s|%.2s|%c%c",L"ab",L"cd",L"efgh",0xe9,0x4e00); printf("vs=%d:",n); for(int i=0;i<n;i++) printf(" %x",b[i]); printf("\n");
  n=_scwprintf(L"%d %s",12345,L"xyz"); printf("sc=%d\n",n);
  n=wprintf(L"wprintf %ls %d %hs\n",L"ok",7,"nar"); printf("ret=%d\n",n);
  n=fwprintf(stderr,L"fwprintf %ls\n",L"err"); printf("ret=%d\n",n);
  return 0;}
