#include "mrim_session.h"
#include "mrim_xstatus_wire.h"
#include <cassert>
#include <iostream>
using namespace pmlmrim;
static std::string raw(const Bytes& b){return std::string(b.begin(),b.end());}
static Packet msg(uint16_t minor,uint32_t flags,const std::string& text){Packet p;p.minor=minor;p.command=MESSAGE_ACK;put32(p.body,10);put32(p.body,flags);putString(p.body,"person@mail.ru");putString(p.body,text);putString(p.body,"");return p;}
static Packet presence(uint16_t minor,const std::string& title,const std::string& desc){Packet p;p.minor=minor;p.command=USER_STATUS;put32(p.body,ONLINE);putString(p.body,"STATUS_ONLINE");putString(p.body,title);putString(p.body,desc);putString(p.body,"person@mail.ru");put32(p.body,0x2df);putString(p.body,"client=agent");return p;}
int main(){
 const std::string text=u8"Привет, мир! Ёж", cp=utf8ToMrimText(text), le=utf8ToMrimUnicode(text);
 assert(cp!=text&&le!=text&&mrimTextToUtf8(cp)==text);
 assert(parseIncomingMessage(msg(15,0,cp)).text==text);
 assert(parseIncomingMessage(msg(15,0,le)).text==text); // server bridge omits Unicode bit
 assert(parseIncomingMessage(msg(20,0,le)).text==text);
 assert(parseIncomingMessage(msg(20,0x00200000,cp)).text==text);
 assert(parseIncomingMessage(msg(20,0x00100000,le)).text==text);
 assert(parseIncomingMessage(msg(20,0x00300000,cp)).text==text);
 assert(parseIncomingMessage(msg(20,0,"test")).text=="test");
 assert(parseIncomingMessage(msg(20,0,"\xcf\xf0\xe8\xe2\xe5\xf2")).text==u8"Привет");
 assert(parseIncomingMessage(msg(20,0,utf8ToMrimUnicode(u8"😀"))).text==u8"😀");
 assert(parseIncomingMessage(msg(20,0x00100000,le+std::string(2,'\0'))).text==text);
 assert(parseIncomingMessage(msg(15,0," ")).text==" ");
 assert(parseIncomingMessage(msg(15,8,"AgAAAAEAAABhAgAAAGhp")).text=="hi");
 bool bad=false;try{parseIncomingMessage(msg(20,0x00100000,std::string("\x00\xd8",2)));}catch(...){bad=true;}assert(bad);
 for(auto version:{15,20}) for(auto wire:{cp,le}){auto s=parseStatusUpdate(presence(version,wire,wire));assert(s.email=="person@mail.ru"&&s.status==ONLINE&&s.xstatusTitle==text&&s.xstatusDescription==text&&s.userAgent=="client=agent");}
 Packet r;r.minor=20;r.command=CONTACT_LIST2;put32(r.body,0);put32(r.body,0);putString(r.body,"us");putString(r.body,"uussuussssus");put32(r.body,0);put32(r.body,0);putString(r.body,"person@mail.ru");putString(r.body,"Name");put32(r.body,0);put32(r.body,ONLINE);putString(r.body,"");putString(r.body,"STATUS_ONLINE");putString(r.body,le);putString(r.body,cp);put32(r.body,0x2df);putString(r.body,"agent");auto list=parseRoster(r);assert(list.size()==1&&list[0].xstatusTitle==text&&list[0].xstatusDescription==text);
 Packet p;auto post=makeMicroblogPost(9,L"Привет");assert(decodeOne(post,p)&&post.empty()&&p.minor==20&&p.command==CHANGE_USER_BLOG_STATUS&&p.sequence==9);Bytes expected;put32(expected,1);putString(expected,utf8ToMrimUnicode(u8"Привет"));assert(p.body==expected);
 post=makeMicroblogPost(10,L"😀");assert(decodeOne(post,p)&&p.body.size()==12&&p.body[4]==4&&p.body[8]==0x3d&&p.body[9]==0xd8&&p.body[10]==0&&p.body[11]==0xde);
 post=makeMicroblogPost(11,std::wstring(160,L'a'));assert(decodeOne(post,p)&&p.body.size()==328);
 bad=false;try{makeMicroblogPost(12,std::wstring(161,L'a'));}catch(...){bad=true;}assert(bad);
 bad=false;try{makeMicroblogPost(13,std::wstring(1,wchar_t(0xd800)));}catch(...){bad=true;}assert(bad);
 Packet n;n.command=USER_BLOG_STATUS;n.minor=20;put32(n.body,1);putString(n.body,"person@mail.ru");put32(n.body,5);put32(n.body,1);put32(n.body,123);putString(n.body,utf8ToMrimUnicode(u8"Привет"));putString(n.body,"");auto blog=parseBlogUpdate(n);assert(blog.sender=="person@mail.ru"&&blog.postId==0x100000005ull&&blog.timestamp==123&&blog.text==L"Привет");
 auto old=makeHello(1);assert(decodeOne(old,p)&&p.minor==15);auto modern=makeHello(1,20);assert(decodeOne(modern,p)&&p.minor==20);old=makePing(2);assert(decodeOne(old,p)&&p.minor==15);modern=makePing(2,20);assert(decodeOne(modern,p)&&p.minor==20);old=makeStatus(3,AWAY);assert(decodeOne(old,p)&&p.body.size()==4&&p.minor==15);modern=makeStatus(3,AWAY,20);assert(decodeOne(modern,p)&&p.minor==20&&p.body.size()>4);
 pmlmrim_xstatus::State st;st.status=4;st.uri="status_16";st.title=le;st.description=le;modern=pmlmrim_xstatus::makeChangePacket(4,st,1,20);assert(decodeOne(modern,p)&&p.minor==20);
 std::cout<<"MRIM message, presence, microblog and session version tests passed\n";
}
