#pragma once
#include "mrim_wire.h"
#include <string>
#include <map>
namespace pmlmrim {
constexpr uint32_t CONTACT_FLAG_REMOVED=1u;
struct RosterContact { std::string email, nickname, groupName, phones; uint32_t id=0; uint32_t status=0, flags=0, group=0, serverFlags=0; bool hasServerFlags=false; std::string xstatusUri, xstatusTitle, xstatusDescription; };
std::vector<RosterContact> parseRoster(const Packet&);
Bytes makeAddContact(uint32_t seq, const std::string& email);
Bytes makeRemoveContact(uint32_t seq,const RosterContact&,uint16_t minor=15);
struct ContactAck { uint32_t status=0,id=0xffffffffu; };
ContactAck parseContactAck(const Packet&);
Bytes makeAuthorizationGrant(uint32_t seq, const std::string& email);
Bytes makeAuthorizationRequest(uint32_t seq, const std::string& email, const std::string& reason);
struct HelloAck { uint32_t pingSeconds=0; };
struct StatusUpdate { uint32_t status=0; std::string email, xstatusUri, xstatusTitle, xstatusDescription, userAgent; };
constexpr uint32_t MULTICHAT_FLAG=0x00400000u;
enum MultiChatType : uint32_t { MC_MESSAGE=0, MC_GET_MEMBERS=1, MC_MEMBERS=2, MC_ADD_MEMBERS=3, MC_ATTACHED=4, MC_DETACHED=5, MC_DESTROYED=6, MC_INVITE=7 };
bool isChatAddress(const std::string&);
struct MultiChat { uint32_t type=0; std::string name, actor, owner; std::vector<std::string> members; };
MultiChat parseMultiChat(const std::string&);
std::string decodeAuthReason(const std::string&,bool unicode);
Bytes makeChatMembersRequest(uint32_t, const std::string&);
Bytes makeChatAttach(uint32_t, const std::string&, const std::string&, const std::vector<std::string>& = {});
std::string parseChatAddAck(const Packet&);
struct IncomingMessage { uint32_t id=0, flags=0; std::string sender, text; MultiChat chat; bool hasChat=false; size_t rawTextBytes=0, rawRtfBytes=0; };
HelloAck parseHelloAck(const Packet&);
StatusUpdate parseStatusUpdate(const Packet&);
IncomingMessage parseIncomingMessage(const Packet&);
std::string parseLoginRejection(const Packet&);
std::string mrimTextToUtf8(const std::string&);
std::string utf8ToMrimText(const std::string&);
std::string utf8ToMrimUnicode(const std::string&);
Bytes makeMessageReceived(uint32_t sequence, uint32_t messageId, const std::string& sender, bool standard=false);
Bytes makeTextMessage(uint32_t sequence, const std::string& recipient, const std::string& utf8Text, bool preferUtf16 = true);
}

namespace pmlmrim {
struct ProfileResult { uint32_t status=0; std::map<std::string,std::string> fields; };
Bytes makeProfileRequest(uint32_t sequence, const std::string& email);
ProfileResult parseProfileResponse(const Packet& packet);
}

// MRIM file-transfer control packets (transport and Miranda UI are separate).
namespace pmlmrim {
struct FileOffer { std::string peer, files, extra, addresses; uint32_t id=0, totalSize=0; };
struct FileOfferAck { uint32_t status=0, id=0; std::string peer, addresses; };
Bytes makeFileOffer(uint32_t seq, const FileOffer& offer, uint16_t minor=15);
Bytes makeFileOfferAck(uint32_t seq, const FileOfferAck& ack, uint16_t minor=15);
FileOffer parseFileOffer(const Packet& packet);
FileOfferAck parseFileOfferAck(const Packet& packet);
}
