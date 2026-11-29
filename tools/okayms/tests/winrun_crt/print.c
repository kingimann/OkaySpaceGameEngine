// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): msvcrt's printf, compared with Wine.
#include <stdio.h>
#include <math.h>
#include <string.h>
#include <errno.h>
int main(){
 printf("[%e][%E][%g][%G][%.3e]\n",1.0,12345.678,1e-5,1e20,0.0);
 printf("[%f][%.20f][%.0f][%.0f][%.1f][%.2f]\n",1.5,0.1,0.5,2.5,0.25,1.005);
 printf("[%f][%f][%f][%e][%g]\n",INFINITY,-INFINITY,NAN,INFINITY,-NAN);
 printf("[%p][%p]\n",(void*)0x12ab,(void*)0);
 printf("[%a][%A]\n",1.0,-0.5);
 printf("[%lld][%I64d][%I64x][%I32d][%Id][%llu]\n",-5LL,123456789012LL,255LL,7,(long long)9,18446744073709551615ULL);
 printf("[%hhd][%hd][%zd][%jd][%td]\n",300,70000,(size_t)5,(long long)6,(long long)7);
 printf("[%ls][%S][%hs][%lc][%C][%c]\n",L"wide",L"WIDE","narrow",(wint_t)L'x',(wint_t)L'y','z');
 printf("[%5s][%-5s][%.2s][%05d][%+d][% d][%#x][%#o][%x][%X]\n","ab","ab","abcdef",42,5,5,255,8,0xbeef,0xbeef);
 printf("[%*d][%-*d][%.*f]\n",6,1,6,2,3,3.14159);
 printf("[%#g][%g][%g][%g][%.0e][%#.0e][%#.0f]\n",1.0,100000.0,1000000.0,0.0001,5.0,5.0,3.0);
 printf("[%s][%10.4f][%-10.2e][%+.3g]\n",(char*)0,3.14159,-2.5,1234.5);
 printf("[%%]\n");
 printf("[%g][%g][%.17g][%.30g]\n",1e-320,1.7976931348623157e308,0.1,1.0/3);
 printf("[%e][%.10e]\n",1e-320,1e300);
 printf("[%#X][%#5x][%-#8o][%.0d][%.0x][%.3d]\n",0,1,9,0,0,7);
 printf("-0: %f %g %e [%a] [%.1a]\n",-0.0,-0.0,0.0,0.0, 1.96875);
 printf("[%.2f][%.1f][%.0f][%5.1f][%010.2f]\n",1.0/0.0,1.0/0.0,1.0/0.0, 1.0/0.0, -1.5);
 printf("[%5.1f][%.0f][%.3e][%g][%g]\n",2.25,1e21,123456789.0,123456.0,1234567.0);
 char b[32]; int k=sprintf(b,"%08.3f|%-6d|",-3.14159,42); printf("%d %s\n",k,b);
 fputs("stderr text\n",stderr); fprintf(stderr,"%s %d\n","fprintf",7);
 return 0;
}
