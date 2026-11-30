// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): files, streams, descriptors, stat, find, compared with Wine.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <windows.h>
static int cmpstr(const void*a,const void*b){return strcmp(*(char**)a,*(char**)b);}
int main(void){
  int r; _mkdir("wrtest"); errno=0; r=_mkdir("wrtest"); printf("mkdir again=%d errno=%d\n",r,errno);
  FILE* f=fopen("wrtest\\a.txt","w"); fprintf(f,"line1\nline2\n"); fputs("third",f); fclose(f);
  f=fopen("wrtest/a.txt","rb"); char buf[64]; size_t n=fread(buf,1,64,f); printf("binary %u bytes:",(unsigned)n); for(size_t i=0;i<n;i++) printf(" %02x",(unsigned char)buf[i]); printf("\n"); fclose(f);
  f=fopen("wrtest/a.txt","r"); n=fread(buf,1,64,f); buf[n]=0; printf("text %u [%s] eof=%d\n",(unsigned)n,buf,feof(f)!=0);
  fseek(f,7,SEEK_SET); long tl=ftell(f); int ch=fgetc(f); printf("tell=%ld c=%c\n",tl,ch); rewind(f); fgets(buf,64,f); printf("fgets [%s] tell=%ld\n",buf,ftell(f));
  ungetc('Z',f); ch=fgetc(f); printf("after ungetc %c",ch); ch=fgetc(f); printf("%c\n",ch); fclose(f);
  f=fopen("wrtest/a.txt","a+"); fputs("+more\n",f); fseek(f,0,SEEK_END); printf("size=%ld\n",ftell(f)); fclose(f);
  int fd=_open("wrtest/b.bin",_O_CREAT|_O_WRONLY|_O_BINARY|_O_TRUNC,_S_IREAD|_S_IWRITE); r=_write(fd,"x\ny\r\nz",6); printf("write=%d\n",r); _close(fd);
  fd=_open("wrtest/b.bin",_O_RDONLY|_O_TEXT); n=_read(fd,buf,64); printf("read text=%d:",(int)n); for(size_t i=0;i<n;i++) printf(" %02x",(unsigned char)buf[i]); printf("\n");
  long long ls=_lseeki64(fd,0,SEEK_END); long long tt=_telli64(fd); r=_eof(fd); printf("lseek=%lld tell=%lld eof=%d\n",ls,tt,r);
  struct _stat64 st; r=_fstat64(fd,&st); printf("fstat=%d size=%lld mode=%o nlink=%d dev=%u\n",r,(long long)st.st_size,st.st_mode,st.st_nlink,st.st_dev); _close(fd);
  r=_stat64("wrtest/b.bin",&st); printf("stat=%d size=%lld mode=%o dev=%u rdev=%u\n",r,(long long)st.st_size,st.st_mode,st.st_dev,st.st_rdev);
  r=_stat64("wrtest",&st); printf("stat dir=%d mode=%o size=%lld\n",r,st.st_mode,(long long)st.st_size);
  errno=0; r=_stat64("wrtest/none",&st); printf("stat missing=%d errno=%d\n",r,errno);
  r=_access("wrtest/b.bin",0); printf("access=%d ",r); r=_access("wrtest/none",0); printf("%d\n",r);
  r=_chmod("wrtest/b.bin",_S_IREAD); printf("chmod=%d ",r); _stat64("wrtest/b.bin",&st); r=_access("wrtest/b.bin",2); printf("ro mode=%o w=%d ",st.st_mode,r); _chmod("wrtest/b.bin",_S_IREAD|_S_IWRITE); _stat64("wrtest/b.bin",&st); printf("rw mode=%o\n",st.st_mode);
  struct __finddata64_t fdat; char* names[16]; int cnt=0; intptr_t h=_findfirst64("wrtest\\*",&fdat);
  if(h!=-1){ do { char line[400]; sprintf(line,"%s attr=%x size=%lld",fdat.name,fdat.attrib,(long long)fdat.size); names[cnt++]=strdup(line); errno=0; SetLastError(0);} while(_findnext64(h,&fdat)==0);
    printf("findnext end errno=%d lasterror=%lu\n",errno,(unsigned long)GetLastError()); _findclose(h);}
  qsort(names,cnt,sizeof(char*),cmpstr); for(int i=0;i<cnt;i++) printf("find %s\n",names[i]);
  errno=0; SetLastError(0); h=_findfirst64("wrtest\\*.zzz",&fdat); printf("find none=%lld errno=%d lasterror=%lu\n",(long long)h,errno,(unsigned long)GetLastError());
  r=rename("wrtest/a.txt","wrtest/c.txt"); printf("rename=%d ",r); f=fopen("wrtest/d.txt","w"); fclose(f); errno=0; r=rename("wrtest/c.txt","wrtest/d.txt"); printf("rename onto=%d errno=%d\n",r,errno);
  r=remove("wrtest/c.txt"); printf("remove=%d ",r); errno=0; r=remove("wrtest/c.txt"); printf("%d errno=%d\n",r,errno);
  remove("wrtest/d.txt"); remove("wrtest/b.bin"); r=_rmdir("wrtest"); printf("rmdir=%d ",r); errno=0; r=_rmdir("wrtest"); printf("%d errno=%d\n",r,errno);
  char cwd[512]; _getcwd(cwd,512); char full[512]; _fullpath(full,"x\\..\\y.txt",512); printf("fullpath ok=%d\n", strncmp(full,cwd,strlen(cwd))==0 && strcmp(full+strlen(cwd),"\\y.txt")==0);
  errno=0; f=fopen("nonexist/x","r"); printf("fopen missing=%p errno=%d\n",(void*)f,errno);
  errno=0; f=fopen("x","q"); printf("bad mode=%p errno=%d\n",(void*)f,errno);
  printf("fileno=%d %d %d\n",_fileno(stdin),_fileno(stdout),_fileno(stderr));
  FILE* t=tmpfile(); fputs("abc",t); rewind(t); printf("tmpfile [%c]\n",fgetc(t)); fclose(t);
  return 0;
}
