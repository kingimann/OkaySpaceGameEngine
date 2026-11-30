// okay-winrun test program (tools/okayms/tests/test_winrun_crt.cpp): ws2_32 sockets and bcrypt random numbers, compared with Wine.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <stdio.h>
#include <string.h>
int main(void){
  WSADATA wd; int r=WSAStartup(MAKEWORD(2,2),&wd); printf("startup=%d ver=%x high=%x\n",r,wd.wVersion,wd.wHighVersion);
  SOCKET a=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP), b=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP); printf("sockets ok=%d\n",a!=INVALID_SOCKET&&b!=INVALID_SOCKET);
  struct sockaddr_in sa; memset(&sa,0,sizeof sa); sa.sin_family=AF_INET; sa.sin_addr.s_addr=htonl(INADDR_LOOPBACK); sa.sin_port=0;
  r=bind(a,(struct sockaddr*)&sa,sizeof sa); int len=sizeof sa; getsockname(a,(struct sockaddr*)&sa,&len); printf("bind=%d len=%d family=%d port ok=%d\n",r,len,sa.sin_family,ntohs(sa.sin_port)!=0);
  u_long nb=1; r=ioctlsocket(b,FIONBIO,&nb); printf("ioctl=%d\n",r);
  char buf[64]; r=recv(b,buf,64,0); printf("recv empty=%d err=%d\n",r,WSAGetLastError());
  r=sendto(b,"ping",4,0,(struct sockaddr*)&sa,sizeof sa); printf("sendto=%d\n",r);
  fd_set rs; FD_ZERO(&rs); FD_SET(a,&rs); struct timeval tv={2,0}; r=select(0,&rs,NULL,NULL,&tv); printf("select=%d isset=%d\n",r,FD_ISSET(a,&rs));
  u_long avail=0; ioctlsocket(a,FIONREAD,&avail); printf("fionread=%lu\n",avail);
  struct sockaddr_in from; int fl=sizeof from; r=recvfrom(a,buf,64,0,(struct sockaddr*)&from,&fl); buf[r>0?r:0]=0; printf("recvfrom=%d [%s] family=%d addr=%s\n",r,buf,from.sin_family,inet_ntoa(from.sin_addr));
  FD_ZERO(&rs); FD_SET(a,&rs); tv.tv_sec=0; tv.tv_usec=10000; r=select(0,&rs,NULL,NULL,&tv); printf("select timeout=%d\n",r);
  int opt=1; r=setsockopt(a,SOL_SOCKET,SO_REUSEADDR,(char*)&opt,sizeof opt); int got=0; int gl=sizeof got; getsockopt(a,SOL_SOCKET,SO_REUSEADDR,(char*)&got,&gl); printf("sockopt=%d got=%d\n",r,got!=0);
  DWORD to=1500; setsockopt(a,SOL_SOCKET,SO_RCVTIMEO,(char*)&to,sizeof to); DWORD tg=0; gl=sizeof tg; getsockopt(a,SOL_SOCKET,SO_RCVTIMEO,(char*)&tg,&gl); printf("rcvtimeo=%lu\n",tg);
  gl=sizeof got; getsockopt(a,SOL_SOCKET,SO_TYPE,(char*)&got,&gl); printf("type=%d\n",got);
  printf("htons=%x htonl=%lx ntohs=%x ntohl=%lx inet_addr=%lx\n",htons(0x1234),htonl(0x12345678),ntohs(0x3412),ntohl(0x78563412),inet_addr("10.1.2.3"));
  struct addrinfo hints, *res=NULL; memset(&hints,0,sizeof hints); hints.ai_family=AF_INET; hints.ai_socktype=SOCK_STREAM; hints.ai_flags=AI_NUMERICHOST;
  r=getaddrinfo("127.0.0.1","80",&hints,&res); printf("getaddrinfo=%d family=%d len=%d port=%d\n",r,res?res->ai_family:-1,res?(int)res->ai_addrlen:-1,res?ntohs(((struct sockaddr_in*)res->ai_addr)->sin_port):-1); if(res) freeaddrinfo(res);
  SOCKET l=socket(AF_INET,SOCK_STREAM,0); sa.sin_port=0; bind(l,(struct sockaddr*)&sa,sizeof sa); listen(l,1); len=sizeof sa; getsockname(l,(struct sockaddr*)&sa,&len);
  SOCKET c=socket(AF_INET,SOCK_STREAM,0); r=connect(c,(struct sockaddr*)&sa,sizeof sa); SOCKET s=accept(l,NULL,NULL); printf("tcp connect=%d accept ok=%d\n",r,s!=INVALID_SOCKET);
  r=send(c,"hello tcp",9,0); int rr=recv(s,buf,64,0); buf[rr>0?rr:0]=0; printf("send=%d recv=%d [%s]\n",r,rr,buf);
  closesocket(c); rr=recv(s,buf,64,0); printf("after close recv=%d\n",rr);
  printf("close=%d %d %d %d\n",closesocket(a),closesocket(b),closesocket(s),closesocket(l)); r=closesocket(a); printf("bad close=%d err=%d\n",r,WSAGetLastError());
  printf("cleanup=%d\n",WSACleanup());
  unsigned char rnd[32]={0}; NTSTATUS st=BCryptGenRandom(NULL,rnd,32,BCRYPT_USE_SYSTEM_PREFERRED_RNG); int nz=0; for(int i=0;i<32;i++) nz+=rnd[i]!=0; printf("random=%lx nonzero ok=%d\n",st,nz>20);
  st=BCryptGenRandom(NULL,rnd,32,0); printf("null handle=%lx\n",st);
  return 0;
}
