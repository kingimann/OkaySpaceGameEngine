// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): the scanf family, compared with Wine.
#include <stdio.h>
#include <string.h>
int main(void){
  int a=0,b=0; unsigned u=0; long l=0; long long ll=0; short sh=0; char s[32]={0}, s2[32]={0}, c3[4]={0}; float f=0; double d=0; int n=-1; void* p=0;
  int r=sscanf("  42 -17 0x1F 077 123456789012 65537","%d %i %x %o %lld %hd",&a,&b,&u,&l,&ll,&sh); printf("r=%d %d %d %u %ld %lld %d\n",r,a,b,u,l,ll,sh);
  r=sscanf("hello world","%s %3s",s,s2); printf("r=%d [%s] [%s]\n",r,s,s2);
  r=sscanf("abcXYZ123","%[a-c]%[^0-9]%n",s,s2,&n); printf("r=%d [%s] [%s] n=%d\n",r,s,s2,n);
  r=sscanf("3.25 -1e3 inf","%f %lf %s",&f,&d,s); printf("r=%d %g %g [%s]\n",r,f,d,s);
  r=sscanf("abc","%3c",c3); printf("r=%d [%.3s]\n",r,c3);
  r=sscanf("10,20","%d,%d",&a,&b); printf("r=%d %d %d\n",r,a,b);
  r=sscanf("10;20","%d,%d",&a,&b); printf("mismatch r=%d\n",r);
  r=sscanf("","%d",&a); printf("empty r=%d\n",r);
  r=sscanf("   ","%d",&a); printf("spaces r=%d\n",r);
  r=sscanf("x","%d",&a); printf("bad r=%d\n",r);
  r=sscanf("5 6","%*d %d",&a); printf("skip r=%d %d\n",r,a);
  r=sscanf("12345","%2d%3d",&a,&b); printf("width r=%d %d %d\n",r,a,b);
  r=sscanf("100%","%d%%",&a); printf("pct r=%d %d\n",r,a);
  r=sscanf("000000000012AB","%p",&p); printf("p r=%d %p\n",r,p);
  r=sscanf("-0x10 +7","%i %u",&a,&u); printf("signs r=%d %d %u\n",r,a,u);
  FILE* fp=fopen("scan.txt","w"); fputs("7 eight 9.5\nnext line\n",fp); fclose(fp);
  fp=fopen("scan.txt","r"); r=fscanf(fp,"%d %s %lf",&a,s,&d); printf("fscanf r=%d %d [%s] %g ",r,a,s,d); r=fscanf(fp," %[^\n]",s); printf("r=%d [%s] ",r,s); r=fscanf(fp,"%d",&a); printf("end r=%d\n",r); fclose(fp); remove("scan.txt");
  return 0;}
