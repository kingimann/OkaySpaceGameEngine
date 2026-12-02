// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): strings, character classes, numbers, sorting, compared with Wine.
#include <stdio.h>
#include <ctype.h>
#include <wctype.h>
#include <wchar.h>
#include <string.h>
#include <stdlib.h>
#include <locale.h>
#include <errno.h>
extern unsigned int __cdecl ___lc_codepage_func(void);
extern int __cdecl ___mb_cur_max_func(void);
static int cmpint(const void*a,const void*b){return *(const int*)a-*(const int*)b;}
int main(void){
 printf("cp=%u mbmax=%d\n",___lc_codepage_func(),___mb_cur_max_func());
 for(int c=-1;c<256;c++){ printf("%d:%x,%x,%x,%x,%x,%x,%x,%x,%x,%x,%x %x %x\n",c,isalpha(c),isupper(c),islower(c),isdigit(c),isxdigit(c),isspace(c),ispunct(c),isalnum(c),isprint(c),isgraph(c),iscntrl(c),toupper(c),tolower(c)); }
 int ws[]={0x41,0x61,0x39,0x20,0x9,0xe9,0xc9,0x100,0x101,0x3b1,0x391,0x430,0x2000,0x3000,0x660,0xff10,0x4e00,0xffff};
 for(int i=0;i<18;i++){wint_t w=ws[i]; printf("w%x:%x,%x,%x,%x,%x,%x %x %x | %x\n",w,iswalpha(w),iswupper(w),iswlower(w),iswdigit(w),iswspace(w),iswpunct(w),towupper(w),towlower(w),iswctype(w,0x1ff));}
 printf("strcmp %d %d %d %d %d\n",strcmp("a","c"),strcmp("c","a"),strncmp("abc","abz",3),memcmp("x","a",1),_stricmp("HeLLo","hello"));
 printf("wcs %d %d %d %u\n",wcscmp(L"a",L"b"),wcsncmp(L"ab",L"az",2),_wcsicmp(L"ABC",L"abd"),(unsigned)wcslen(L"wide"));
 struct lconv*l=localeconv(); printf("[%s][%s][%d][%d]\n",l->decimal_point,l->thousands_sep,l->grouping[0],l->int_frac_digits);
 printf("setlocale %s|%s\n",setlocale(LC_ALL,NULL),setlocale(LC_ALL,"C"));
 errno=0; long a=strtol("99999999999",0,10); printf("%ld %d|",a,errno); printf("%lu %ld %lu\n",strtoul("-1",0,10),strtol("0x1f",0,0),strtoul("077",0,0));
 char*e; double d=strtod("0x1p3",&e); printf("%g [%s]|",d,e); d=strtod("  -12.5e1xyz",&e); printf("%g [%s]|",d,e); errno=0; d=strtod("1e500",&e); printf("%g [%s] %d\n",d,e,errno);
 printf("%I64d %I64u %d %d\n",_strtoi64("-99999999999999999999",0,10),_strtoui64("18446744073709551615",0,10),atoi("  42abc"),atoi("x"));
 long v=strtol("  +123zz",&e,10); printf("%ld [%s] ",v,e); v=strtol("zz",&e,10); printf("%ld [%s]\n",v,e);
 char buf[80]; printf("%s %s %s %s\n",_itoa(-255,buf,16),_itoa(-255,buf+20,10),_i64toa(-1LL,buf+40,2)+60,_ui64toa(1234567890123ULL,buf+20,36));
 char s1[64]="The quick brown fox"; char* t=strtok(s1," "); while(t){printf("<%s>",t); t=strtok(NULL," ");} printf("\n");
 printf("%s|%s|%u|%u|%s|%s\n",strchr("hello",'l'),strrchr("hello",'l'),(unsigned)strspn("aabbc","ab"),(unsigned)strcspn("xyz,","/,"),strstr("haystack","st"),strpbrk("abc;d",";"));
 char s2[32]="MiXeD"; printf("%s ",_strlwr(s2)); printf("%s ",_strupr(s2)); printf("%s\n",_strrev(s2));
 int arr[]={5,3,9,1,7,2,8,6,4,0,15,11,13,12,14,10}; qsort(arr,16,sizeof(int),cmpint); for(int i=0;i<16;i++) printf("%d ",arr[i]); int key=13; int*f=bsearch(&key,arr,16,sizeof(int),cmpint); printf("found=%d\n",(int)(f-arr));
 for(int i=0;i<5;i++) printf("%d ",rand()); srand(7); printf("| %d %d\n",rand(),rand());
 wchar_t wb[32]; size_t n=mbstowcs(wb,"abc\xe9",32); printf("mbstowcs=%u %x ",(unsigned)n,wb[3]); n=wcstombs(buf,L"ok\x100",80); printf("wcstombs=%d errno=%d ",(int)n,errno); n=wcstombs(buf,L"ok\xe9",80); printf("%d %x\n",(int)n,(unsigned char)buf[2]);
 printf("strerror: %s | %s | %s\n",strerror(2),strerror(36),strerror(99));
 printf("abs %d %ld %lld div %d %d\n",abs(-5),labs(-7L),llabs(-9LL),div(17,5).quot,div(17,5).rem);
 char* dup=_strdup("dup"); printf("%s %u\n",dup,(unsigned)strlen(dup)); free(dup);
 printf("strxfrm=%u coll=%d\n",(unsigned)strxfrm(buf,"abc",80),strcoll("a","b"));
 return 0;}
