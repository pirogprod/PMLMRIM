#include "mrim_session.h"
#include <cassert>
#include <iostream>
using namespace pmlmrim;
static std::string raw(const Bytes& b){return std::string(b.begin(),b.end());}
int main(){
 assert(isChatAddress("123@CHAT.AGENT"));assert(!isChatAddress("@chat.agent"));assert(!isChatAddress("x@chat.agent.example"));
 Bytes b;put32(b,MC_MEMBERS);putString(b,std::string("\x22\x04\x35\x04\x41\x04\x42\x04",8));Bytes list;put32(list,2);putString(list,"a@example.org");putString(list,"b@example.org");putString(b,raw(list));putString(b,"a@example.org");auto c=parseMultiChat(raw(b));assert(c.name==u8"Тест"&&c.members.size()==2&&c.owner=="a@example.org");
 b.resize(12);bool bad=false;try{parseMultiChat(raw(b));}catch(...){bad=true;}assert(bad);
 Packet p;auto msg=makeChatMembersRequest(5,"123@chat.agent");assert(decodeOne(msg,p)&&p.minor==20&&p.command==MESSAGE&&p.body[2]==0x40&&p.body.back()==0);
 Packet in;in.command=MESSAGE_ACK;in.minor=20;put32(in.body,1);put32(in.body,MULTICHAT_FLAG|0x00100000);putString(in.body,"123@chat.agent");putString(in.body,std::string("h\0i\0",4));putString(in.body,"");Bytes d;put32(d,MC_MESSAGE);putString(d,std::string("R\0",2));putString(d,"a@example.org");putString(in.body,raw(d));auto m=parseIncomingMessage(in);assert(m.hasChat&&m.text=="hi"&&m.chat.actor=="a@example.org");
 auto login=makeLogin(1,"a@example.org","password");assert(decodeOne(login,p)&&p.minor==15);login=makeLogin(1,"a@example.org","password",ONLINE,"","","",20);assert(decodeOne(login,p)&&p.minor==20);
 auto create=makeChatAttach(2,"","Test",{"a@example.org"});assert(decodeOne(create,p)&&p.command==ADD_CONTACT&&p.minor==20);
 assert(decodeAuthReason("AgAAAAEAAABhBAAAAGgAaQA=",true)=="hi");assert(decodeAuthReason("Please authorize me",true)=="Please authorize me");
 Packet roster;roster.command=CONTACT_LIST2;put32(roster.body,0);put32(roster.body,0);putString(roster.body,"us");putString(roster.body,"uussuus");put32(roster.body,0);put32(roster.body,0);putString(roster.body,"x@example.org");putString(roster.body,"X");put32(roster.body,1);put32(roster.body,1);putString(roster.body,"");auto r=parseRoster(roster);assert(r.size()==1&&r[0].hasServerFlags&&r[0].serverFlags==1);
 std::cout<<"MRIM chat, roster and authorization codec tests passed\n";
}
