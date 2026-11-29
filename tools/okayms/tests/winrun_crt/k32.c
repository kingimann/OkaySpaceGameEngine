// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): kernel32 files, text, environment, time, system information, compared with Wine.
#include <stdio.h>
#include <string.h>
#include <windows.h>
int main(void){
  SetLastError(1234); printf("lasterror=%lu\n",GetLastError());
  HANDLE h=CreateFileW(L"k32test.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL); printf("create ok=%d err=%lu\n",h!=INVALID_HANDLE_VALUE,GetLastError());
  DWORD n=0; BOOL ok=WriteFile(h,"hello world\n",12,&n,NULL); printf("write=%d n=%lu\n",ok,n);
  printf("type=%lu\n",GetFileType(h)); CloseHandle(h);
  h=CreateFileW(L"k32test.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL); printf("again err=%lu\n",GetLastError()); CloseHandle(h);
  h=CreateFileW(L"k32test.txt",GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
  WriteFile(h,"0123456789",10,&n,NULL); LARGE_INTEGER pos,size; pos.QuadPart=4; SetFilePointerEx(h,pos,&pos,FILE_BEGIN); printf("pos=%lld\n",pos.QuadPart);
  char buf[64]={0}; ok=ReadFile(h,buf,3,&n,NULL); printf("read=%d n=%lu [%s]\n",ok,n,buf);
  DWORD lo=SetFilePointer(h,0,NULL,FILE_END); printf("end=%lu\n",lo); ok=ReadFile(h,buf,3,&n,NULL); printf("eof read=%d n=%lu\n",ok,n);
  SetFilePointer(h,6,NULL,FILE_BEGIN); SetEndOfFile(h); GetFileSizeEx(h,&size); DWORD hi=0; printf("size=%lld %lu\n",size.QuadPart,GetFileSize(h,&hi));
  BY_HANDLE_FILE_INFORMATION bi; ok=GetFileInformationByHandle(h,&bi); printf("info=%d attr=%lx size=%lu links=%lu\n",ok,bi.dwFileAttributes,bi.nFileSizeLow,bi.nNumberOfLinks);
  lo=SetFilePointer(h,-100,NULL,FILE_BEGIN); printf("negative seek=%lx err=%lu\n",lo,GetLastError());
  CloseHandle(h);
  printf("attrs=%lx dir=%lx missing=%lx err=%lu\n",GetFileAttributesW(L"k32test.txt"),GetFileAttributesW(L"."),GetFileAttributesW(L"nope.txt"),GetLastError());
  GetFileAttributesW(L"nodir\\nope.txt"); printf("path err=%lu\n",GetLastError());
  WIN32_FILE_ATTRIBUTE_DATA ad; ok=GetFileAttributesExW(L"k32test.txt",GetFileExInfoStandard,&ad); printf("attrex=%d %lx %lu\n",ok,ad.dwFileAttributes,ad.nFileSizeLow);
  h=CreateFileW(L"k32test.txt",GENERIC_READ,0,NULL,CREATE_NEW,0,NULL); printf("create_new fails=%d err=%lu\n",h==INVALID_HANDLE_VALUE,GetLastError());
  h=CreateFileW(L"nope.txt",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL); printf("open missing err=%lu\n",GetLastError());
  ok=CreateHardLinkW(L"k32link.txt",L"k32test.txt",NULL); printf("hardlink=%d\n",ok);
  h=CreateFileW(L"k32other.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL); CloseHandle(h); ok=MoveFileExW(L"k32other.txt",L"k32test.txt",0); printf("move no-replace=%d err=%lu\n",ok,GetLastError());
  ok=MoveFileExW(L"k32link.txt",L"k32moved.txt",MOVEFILE_REPLACE_EXISTING); printf("move=%d\n",ok);
  WIN32_FIND_DATAW fd; HANDLE f=FindFirstFileW(L"k32*.txt",&fd); int cnt=0; if(f!=INVALID_HANDLE_VALUE){ do cnt++; while(FindNextFileW(f,&fd)); printf("find count=%d err=%lu\n",cnt,GetLastError()); FindClose(f);}
  printf("delete=%d %d %d ",DeleteFileW(L"k32moved.txt"),DeleteFileW(L"k32test.txt"),DeleteFileW(L"k32other.txt")); ok=DeleteFileW(L"k32test.txt"); printf("again=%d err=%lu\n",ok,GetLastError());
  ok=CreateDirectoryW(L"k32dir",NULL); printf("mkdir=%d ",ok); ok=RemoveDirectoryW(L"k32dir"); printf("rmdir=%d ",ok); ok=RemoveDirectoryW(L"k32dir"); printf("again=%d err=%lu\n",ok,GetLastError());
  WCHAR full[MAX_PATH], cwd[MAX_PATH]; WCHAR* part; DWORD len=GetFullPathNameW(L"a\\..\\b\\c.txt",MAX_PATH,full,&part); GetCurrentDirectoryW(MAX_PATH,cwd);
  printf("full len ok=%d part=%ls tail=%ls\n",len==wcslen(full), part, full+wcslen(cwd));
  printf("small=%lu\n",GetFullPathNameW(L"x",2,full,NULL)-(DWORD)wcslen(cwd));
  WCHAR tmp[MAX_PATH]; len=GetTempPathW(MAX_PATH,tmp); printf("temp ends with backslash=%d\n",len>0&&tmp[len-1]==L'\\');
  WCHAR w[16]; int r=MultiByteToWideChar(CP_UTF8,0,"h\xc3\xa9\xe2\x82\xac",-1,w,16); printf("mb2w=%d %x %x %x\n",r,w[1],w[2],w[3]);
  printf("mb2w size=%d ",MultiByteToWideChar(CP_UTF8,0,"abc",3,NULL,0)); r=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,"a\xff",2,w,16); printf("invalid=%d err=%lu ",r,GetLastError()); r=MultiByteToWideChar(CP_UTF8,0,"a\xff",2,w,16); printf("lenient=%d %x\n",r,w[1]);
  char out[16]; r=WideCharToMultiByte(CP_UTF8,0,L"h\xe9\x20ac",-1,out,16,NULL,NULL); printf("w2mb=%d",r); for(int i=0;i<r;i++) printf(" %02x",(unsigned char)out[i]); printf("\n");
  r=WideCharToMultiByte(CP_UTF8,0,L"abcdef",6,out,3,NULL,NULL); printf("too small=%d err=%lu\n",r,GetLastError());
  r=MultiByteToWideChar(1252,0,"\x80\xe9",2,w,16); printf("1252=%d %x %x\n",r,w[0],w[1]); BOOL used=0; r=WideCharToMultiByte(1252,0,L"\x20ac\x4e00",2,out,16,"#",&used); printf("to1252=%d %02x %c used=%d\n",r,(unsigned char)out[0],out[1],used);
  SetEnvironmentVariableW(L"OKAY_K32",L"value"); WCHAR ev[32]; DWORD el=GetEnvironmentVariableW(L"okay_k32",ev,32); printf("env=%lu %ls small=%lu ",el,ev,GetEnvironmentVariableW(L"OKAY_K32",ev,2));
  SetEnvironmentVariableW(L"OKAY_K32",NULL); el=GetEnvironmentVariableW(L"OKAY_K32",ev,32); printf("gone=%lu err=%lu\n",el,GetLastError());
  char* msg=NULL; DWORD ml=FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,NULL,2,0,(LPSTR)&msg,0,NULL); printf("msg ok=%d crlf=%d\n",ml>0,ml>2&&msg[ml-2]==13&&msg[ml-1]==10); LocalFree(msg);
  char mb[64]; DWORD_PTR fa[2]={(DWORD_PTR)"world",(DWORD_PTR)42}; ml=FormatMessageA(FORMAT_MESSAGE_FROM_STRING|FORMAT_MESSAGE_ARGUMENT_ARRAY,"Hello %1, %2!d!%%%n",0,0,mb,64,(va_list*)fa); printf("fmt=%lu [%s]\n",ml,mb);
  LARGE_INTEGER fq,c1,c2; QueryPerformanceFrequency(&fq); QueryPerformanceCounter(&c1); QueryPerformanceCounter(&c2); printf("qpc ok=%d\n",fq.QuadPart>0&&c2.QuadPart>=c1.QuadPart);
  ULONGLONG t1=GetTickCount64(); printf("tick ok=%d\n",t1>0);
  FILETIME ft; GetSystemTimeAsFileTime(&ft); SYSTEMTIME st; FileTimeToSystemTime(&ft,&st); SYSTEMTIME lt; GetLocalTime(&lt); printf("year ok=%d\n",st.wYear>=2024&&lt.wYear>=2024);
  ft.dwLowDateTime=0xd53e8000; ft.dwHighDateTime=0x019db1de; FileTimeToSystemTime(&ft,&st); printf("1970: %u-%u-%u %u:%u wd=%u\n",st.wYear,st.wMonth,st.wDay,st.wHour,st.wMinute,st.wDayOfWeek);
  st.wYear=2023; st.wMonth=11; st.wDay=14; st.wHour=22; st.wMinute=13; st.wSecond=20; st.wMilliseconds=5; SystemTimeToFileTime(&st,&ft); printf("ft=%08lx%08lx\n",ft.dwHighDateTime,ft.dwLowDateTime);
  TIME_ZONE_INFORMATION tz; DWORD tzr=GetTimeZoneInformation(&tz); printf("tz=%lu bias=%ld\n",tzr,tz.Bias);
  SYSTEM_INFO si; GetSystemInfo(&si); printf("arch=%u page=%lu gran=%lu cpus ok=%d type=%lu\n",si.wProcessorArchitecture,si.dwPageSize,si.dwAllocationGranularity,si.dwNumberOfProcessors>0,si.dwProcessorType);
  MEMORYSTATUSEX ms; ms.dwLength=sizeof ms; ok=GlobalMemoryStatusEx(&ms); printf("memstatus=%d total ok=%d\n",ok,ms.ullTotalPhys>0);
  ms.dwLength=0; ok=GlobalMemoryStatusEx(&ms); printf("bad length=%d err=%lu\n",ok,GetLastError());
  FILETIME a,b,c,d; printf("proctimes=%d\n",GetProcessTimes(GetCurrentProcess(),&a,&b,&c,&d));
  HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,100); char* gp=GlobalLock(g); printf("global zero=%d size=%u ",gp[99]==0,(unsigned)GlobalSize(g)); GlobalUnlock(g); printf("free=%p\n",GlobalFree(g));
  HANDLE heaps[4]; int nh=GetProcessHeaps(4,heaps)>=1; printf("heaps ok=%d same=%d lock=%d unlock=%d\n",nh,heaps[0]==GetProcessHeap(),HeapLock(GetProcessHeap()),HeapUnlock(GetProcessHeap()));
  printf("dbcs=%d pid ok=%d\n",IsDBCSLeadByteEx(CP_UTF8,0xe9),GetCurrentProcessId()>0);
  ULARGE_INTEGER fa1,tot,fr; ok=GetDiskFreeSpaceExW(L".",&fa1,&tot,&fr); printf("diskfree=%d ok=%d\n",ok,tot.QuadPart>0);
  WCHAR vn[64]; HANDLE vh=FindFirstVolumeW(vn,64); printf("volume ok=%d prefix=%d ",vh!=INVALID_HANDLE_VALUE, wcsncmp(vn,L"\\\\?\\Volume{",11)==0); printf("close=%d\n",FindVolumeClose(vh));
  unsigned char hb[128]; for(int i=0;i<128;i++) hb[i]=(unsigned char)(0x80+i); WCHAR hw[128];
  for(int cp=0;cp<2;cp++){ int k=MultiByteToWideChar(cp?1252:437,0,(char*)hb,128,hw,128); printf("cp%d:",cp?1252:437); for(int i=0;i<k;i++) printf(" %04x",hw[i]); printf("\n"); }
  return 0;
}
