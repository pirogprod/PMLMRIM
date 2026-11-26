#include "mrim_session.h"
#include <cassert>
#include <iostream>
int main(){using namespace pmlmrim;FileOffer f;f.peer="a@example.org";f.id=1234;f.totalSize=10;f.files="file.txt;10;";f.addresses="127.0.0.1:12345;";auto raw=makeFileOffer(19,f);Packet p;assert(decodeOne(raw,p));assert(raw.empty());auto got=parseFileOffer(p);assert(got.peer==f.peer&&got.id==f.id&&got.files==f.files&&got.addresses==f.addresses);FileOfferAck a;a.peer=f.peer;a.id=f.id;a.status=1;a.addresses=f.addresses;raw=makeFileOfferAck(20,a);assert(decodeOne(raw,p));auto b=parseFileOfferAck(p);assert(b.status==1&&b.id==1234); p.body.pop_back();bool threw=false;try{parseFileOfferAck(p);}catch(const std::exception&){threw=true;}assert(threw);for(uint16_t minor : {15,20}) {
 auto offer=makeFileOffer(42,f,minor); assert(decodeOne(offer,p)); assert(p.minor==minor && p.command==FILE_TRANSFER && p.sequence==42 && parseFileOffer(p).files==f.files);
 for(uint32_t status=0;status<=4;++status) { a.status=status; auto reply=makeFileOfferAck(43,a,minor); assert(decodeOne(reply,p)); assert(p.minor==minor && p.command==FILE_TRANSFER_ACK && p.sequence==43 && parseFileOfferAck(p).status==status); }
 }
 std::cout<<"MRIM file codec tests passed\n";}
