// okay-winrun test program (tools/okaywinrun/crt_tests.sh): the wide scanf family (swscanf, fwscanf, wscanf and their
// v forms), compared with Wine. Our own test.
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
static int vs(const wchar_t* t, const wchar_t* f, ...) { va_list ap; va_start(ap, f); int r = vswscanf(t, f, ap); va_end(ap); return r; }
static void units(const char* tag, const wchar_t* w) { printf("%s:", tag); for (; *w; ++w) printf(" %x", (unsigned)*w); printf("\n"); }
int main(void){
  int a=0,b=0; unsigned u=0; long long ll=0; short sh=0; float f=0; double d=0; int n=-1;
  wchar_t ws[32]={0}, ws2[32]={0}; char ns[32]={0}; wchar_t wc[4]={0}; char nc[4]={0};
  int r=swscanf(L"  42 -17 0x1F 077 123456789012 65537",L"%d %i %x %o %lld %hd",&a,&b,&u,&n,&ll,&sh); printf("r=%d %d %d %u %d %lld %d\n",r,a,b,u,n,ll,sh);
  r=swscanf(L"hello w\x00e9rld",L"%s %3s",ws,ws2); printf("r=%d ",r); units("s",ws); units("3s",ws2);
  r=swscanf(L"narrow wide",L"%hs %ls",ns,ws); printf("r=%d [%s] ",r,ns); units("ls",ws);
  r=swscanf(L"upper CASE",L"%S %s",ns,ws); printf("r=%d [%s] ",r,ns); units("s",ws);
  r=swscanf(L"xy",L"%c%C",wc,nc); printf("r=%d %x %x\n",r,(unsigned)wc[0],(unsigned)(unsigned char)nc[0]);
  r=swscanf(L"abc\x4e00\x4e01XYZ123",L"%[a-c\x4e00]%[^0-9]%n",ws,ws2,&n); printf("r=%d n=%d ",r,n); units("set",ws); units("neg",ws2);
  r=swscanf(L"3.25 -1e3 inf",L"%f %lf %s",&f,&d,ws); printf("r=%d %g %g ",r,f,d); units("w",ws);
  r=swscanf(L"10,20",L"%d,%d",&a,&b); printf("r=%d %d %d\n",r,a,b);
  r=swscanf(L"10;20",L"%d,%d",&a,&b); printf("mismatch r=%d\n",r);
  r=swscanf(L"",L"%d",&a); printf("empty r=%d\n",r);
  r=swscanf(L"x",L"%d",&a); printf("bad r=%d\n",r);
  r=swscanf(L"5 6",L"%*d %d",&a); printf("skip r=%d %d\n",r,a);
  r=swscanf(L"12345",L"%2d%3d",&a,&b); printf("width r=%d %d %d\n",r,a,b);
  r=swscanf(L"100%",L"%d%%",&a); printf("pct r=%d %d\n",r,a);
  r=vs(L"7 \x00e9t\x00e9",L"%d %ls",&a,ws); printf("v r=%d %d ",r,a); units("v",ws);
  FILE* fp=fopen("wscan.txt","w"); fputs("7 eight 9.5\nnext line\n",fp); fclose(fp);
  fp=fopen("wscan.txt","r"); r=fwscanf(fp,L"%d %ls %lf",&a,ws,&d); printf("fwscanf r=%d %d %g ",r,a,d); units("f",ws);
  r=fwscanf(fp,L" %l[^\n]",ws); printf("r=%d ",r); units("line",ws); r=fwscanf(fp,L"%d",&a); printf("end r=%d\n",r); fclose(fp); remove("wscan.txt");
  r=wscanf(L"%d %ls",&a,ws); printf("wscanf r=%d %d ",r,a); units("in",ws);
  return 0;}
