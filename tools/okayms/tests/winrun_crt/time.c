// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): time and strftime, compared with Wine.
#include <stdio.h>
#include <time.h>
#include <string.h>
#include <errno.h>
int main(){
 __time64_t t=1700000000LL; struct tm*g=_gmtime64(&t); char b[256];
 const char* f[]={"%a %A %b %B %c %d %H %I %j %m %M %p %S %U %w %W %x %X %y %Y %%","%#c|%#x|%#d|%#H|%#j","%I%%%p","%e","%k", "%D", "%T", "%F", "%h %n %t %r %R %G %g %V %u %C"};
 for(int i=0;i<9;i++){ errno=0; size_t n=strftime(b,sizeof b,f[i],g); printf("%d [%s] n=%u e=%d\n",i,n?b:"",(unsigned)n,errno);}
 printf("%d %d %d %d %d %d %d %d %d\n",g->tm_sec,g->tm_min,g->tm_hour,g->tm_mday,g->tm_mon,g->tm_year,g->tm_wday,g->tm_yday,g->tm_isdst);
 struct tm* l=_localtime64(&t); printf("local %d:%d dst=%d\n",l->tm_hour,l->tm_min,l->tm_isdst);
 struct tm m={0}; m.tm_year=124; m.tm_mon=1; m.tm_mday=30; m.tm_hour=12; m.tm_isdst=-1; printf("mk=%lld mday=%d mon=%d\n",(long long)_mktime64(&m),m.tm_mday,m.tm_mon);
 __time64_t neg=-5; printf("neg=%p\n",(void*)_gmtime64(&neg));
 printf("asctime=[%s]\n",asctime(g));
 n: printf("small=%u\n",(unsigned)strftime(b,5,"%Y-%m",g));
 return 0;}
