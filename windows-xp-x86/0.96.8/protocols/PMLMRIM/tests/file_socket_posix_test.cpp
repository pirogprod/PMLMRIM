#include "mrim_file_session.h"
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <thread>
#include <exception>
#include <cassert>
#include <iostream>
#include <algorithm>
#include <cstring>
using namespace pmlmrim;
int main(){
 int fd[2]; assert(socketpair(AF_UNIX,SOCK_STREAM,0,fd)==0);
 timeval timeout{5,0};for(int s:fd){setsockopt(s,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));setsockopt(s,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));}
 std::vector<std::string> input={std::string(9000,'x'),std::string("a\0b",3),""},output(3);input[0][1023]='\0';
 std::vector<TransferItem> files={{"data.bin",9000},{"test.bin",3},{"empty.txt",0}};
 auto reader=[](int s)->ReadBytes{return [s](char* p,size_t n){return (int)recv(s,p,std::min(n,size_t(71)),0);};};
 auto writer=[](int s)->WriteBytes{return [s](const char* p,size_t n){return (int)send(s,p,std::min(n,size_t(53)),MSG_NOSIGNAL);};};
 std::exception_ptr left,right;
 std::thread sender([&]{try{serveFileRequests(reader(fd[0]),writer(fd[0]),"sender@mail.ru","recipient@mail.ru",files,[&](const TransferItem& f)->ReadBytes{size_t i=&f-&files[0];return [&,i,pos=size_t(0)](char* dst,size_t n)mutable{n=std::min(n,input[i].size()-pos);memcpy(dst,input[i].data()+pos,n);pos+=n;return (int)n;};});}catch(...){left=std::current_exception();}shutdown(fd[0],SHUT_RDWR);});
 try{requestFiles(reader(fd[1]),writer(fd[1]),"sender@mail.ru","recipient@mail.ru",files,[&](const TransferItem& f)->WriteBytes{size_t i=&f-&files[0];return [&,i](const char* src,size_t n){output[i].append(src,n);return (int)n;};});}catch(...){right=std::current_exception();}
 shutdown(fd[1],SHUT_RDWR);sender.join();close(fd[0]);close(fd[1]);if(left)std::rethrow_exception(left);if(right)std::rethrow_exception(right);assert(output==input);
 bool readCalled=false,cancelled=false;try{requestFiles([&](char*,size_t){readCalled=true;return -1;},[](const char*,size_t n){return (int)n;},"sender@mail.ru","recipient@mail.ru",files,[](const TransferItem&)->WriteBytes{return [](const char*,size_t n){return (int)n;};},{},[]{return true;});}catch(const std::runtime_error&){cancelled=true;}assert(cancelled&&!readCalled);
 std::cout<<"MRIM socket stream round trip and cancelled handshake passed\n";
}
