#include "mrim_session.h"
#include <cassert>
#include <iostream>
using namespace pmlmrim;
static void row(Bytes& body,uint32_t flags,const std::string& email,const std::string& nick,const std::string& phone){
 put32(body,flags);put32(body,3);putString(body,email);putString(body,nick);put32(body,1);put32(body,0);putString(body,phone);
}
int main(){
 Packet roster;roster.command=CONTACT_LIST2;put32(roster.body,0);put32(roster.body,1);putString(roster.body,"us");putString(roster.body,"uussuus");put32(roster.body,2);putString(roster.body,"General");
 row(roster.body,0,"one@example.org","One","");row(roster.body,0,"phone","Phone","123");row(roster.body,1,"gone@example.org","Gone","");row(roster.body,8,"last@example.org","Last","555");
 auto contacts=parseRoster(roster);assert(contacts.size()==3);assert(contacts[0].id==20&&contacts[1].id==22&&contacts[2].id==23);assert(contacts[1].flags&CONTACT_FLAG_REMOVED);assert(contacts[2].phones=="555"&&contacts[2].group==3);
 Packet got;auto raw=makeRemoveContact(91,contacts[2]);assert(decodeOne(raw,got)&&raw.empty());assert(got.command==0x101b&&got.sequence==91&&got.minor==15);
 Bytes expected;put32(expected,23);put32(expected,9);put32(expected,3);putString(expected,"last@example.org");putString(expected,"Last");putString(expected,"555");assert(got.body==expected);
 auto unicode=contacts[2];unicode.flags=0x200;unicode.nickname=u8"Тест";raw=makeRemoveContact(92,unicode,20);assert(decodeOne(raw,got)&&got.minor==20);expected.clear();put32(expected,23);put32(expected,0x201);put32(expected,3);putString(expected,"last@example.org");putString(expected,std::string("\x22\x04\x35\x04\x41\x04\x42\x04",8));putString(expected,"555");assert(got.body==expected);
 bool bad=false;try{auto c=contacts[2];c.id=0;makeRemoveContact(1,c);}catch(const std::exception&){bad=true;}assert(bad);
 Packet ack;ack.command=ADD_CONTACT_ACK;put32(ack.body,0);put32(ack.body,44);auto a=parseContactAck(ack);assert(a.status==0&&a.id==44);ack.body.resize(4);assert(parseContactAck(ack).id==0xffffffffu);ack.command=MODIFY_CONTACT_ACK;assert(parseContactAck(ack).status==0);ack.body[0]=4;assert(parseContactAck(ack).status==4);ack.body.resize(3);bad=false;try{parseContactAck(ack);}catch(const std::exception&){bad=true;}assert(bad);
 Packet old;old.command=CONTACT_LIST_ACK;put32(old.body,0);put32(old.body,0xA00+3*0x100);old.body.resize(8+0xA00,0);
 for(auto s:{std::string("00000000 00000000 one@example.org 03One"),std::string("invalid"),std::string("00000000 00000001 last@example.org 04Last")}){s.resize(0x100,' ');old.body.insert(old.body.end(),s.begin(),s.end());}
 contacts=parseRoster(old);assert(contacts.size()==2&&contacts[0].id==20&&contacts[1].id==22&&contacts[1].group==1);
 std::cout<<"Roster delete codec: passed\n";
}
