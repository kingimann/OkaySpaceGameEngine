// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): start-up, arguments, environment, atexit, threads, signals, exit code, compared with Wine.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <process.h>
#include <windows.h>
static void first(void){ printf("atexit first-registered\n"); }
static void second(void){ printf("atexit second-registered\n"); }
static volatile LONG counter;
static unsigned __stdcall worker(void* p){ int n=*(int*)p; for(int i=0;i<1000;i++) InterlockedIncrement(&counter); return (unsigned)n*2; }
static void onsig(int s){ printf("signal %d\n",s); }
int main(int argc,char**argv){
  printf("argc=%d", argc); for(int i=1;i<argc;i++) printf(" [%s]",argv[i]); printf("\n");
  atexit(first); atexit(second);
  _putenv("OKAY_CRT_TEST=hello"); printf("getenv=%s lower=%s\n",getenv("OKAY_CRT_TEST"),getenv("okay_crt_test"));
  _putenv("OKAY_CRT_TEST="); printf("after remove=%p\n",(void*)getenv("OKAY_CRT_TEST"));
  int args[4]={1,2,3,4}; HANDLE h[4];
  for(int i=0;i<4;i++) h[i]=(HANDLE)_beginthreadex(NULL,0,worker,&args[i],0,NULL);
  WaitForMultipleObjects(4,h,TRUE,INFINITE);
  for(int i=0;i<4;i++){ DWORD code=0; GetExitCodeThread(h[i],&code); printf("thread %d exit %lu\n",i,code); CloseHandle(h[i]); }
  printf("counter=%ld\n",counter);
  signal(SIGINT,onsig); raise(SIGINT); signal(SIGFPE,SIG_IGN); printf("ignored=%d\n",raise(SIGFPE));
  fprintf(stderr,"to stderr %d\n",5);
  char buf[16]; int n=_snprintf(buf,5,"%s","abcdefgh"); printf("snprintf=%d [%.5s] ",n,buf); n=_snprintf(buf,16,"%d",42); printf("%d [%s] scprintf=%d\n",n,buf,_scprintf("%08.3f",3.14159));
  sprintf(buf,"%5.1f|",2.25); puts(buf); putchar('!'); putchar('\n');
  setvbuf(stdout,NULL,_IONBF,0); printf("unbuffered now\n");
  exit(argc > 1 ? atoi(argv[1]) : 0);
}
