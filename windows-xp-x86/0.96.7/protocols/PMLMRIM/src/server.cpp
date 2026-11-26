#include "stdafx.h"
#include <cstdio>
#include <windows.h>
#include "mrim_redirector.h"

// Local roster diagnostics without requiring the optional Netlib logger plugin.
// Stores counts only: no passwords, emails or chat messages.
static void WriteRosterDiagnostics(unsigned parsed, unsigned imported, unsigned dbTotal, unsigned bodyBytes)
{
 char folder[MAX_PATH] = {};
 DWORD n = GetTempPathA(MAX_PATH, folder);
 if (n == 0 || n >= MAX_PATH) return;
 std::string path(folder); path += "PMLMRIM-roster.txt";
 FILE* fp = nullptr;
 if (fopen_s(&fp, path.c_str(), "a") != 0 || !fp) return;
 SYSTEMTIME t; GetLocalTime(&t);
 fprintf(fp, "%04u-%02u-%02u %02u:%02u:%02u  ROSTER: parsed=%u imported=%u database=%u bodyBytes=%u\n",
  t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, parsed, imported, dbTotal, bodyBytes);
 fclose(fp);
}

// x86 step trace: records no credentials, addresses, or message text.
static void MrimX86Trace(const char* step, unsigned value = 0)
{
#if defined(_M_IX86)
 char temp[MAX_PATH] = {};
 DWORD n = GetTempPathA(MAX_PATH, temp);
 if (!n || n >= MAX_PATH) return;
 std::string path(temp); path += "PMLMRIM-x86-FIX-TRACE.txt";
 FILE* f = nullptr;
 if (fopen_s(&f, path.c_str(), "a") != 0 || !f) return;
 fprintf(f, "tick=%lu tid=%lu %s value=%u\n",
  (unsigned long)GetTickCount(), (unsigned long)GetCurrentThreadId(), step, value);
 fclose(f);
#else
 (void)step; (void)value;
#endif
}

void CMrimProto::HandlePacket(const pmlmrim::Packet& p){
 MrimX86Trace("PACKET received", p.command);

 if(p.command==pmlmrim::LOGIN_ACK||p.command==pmlmrim::CONTACT_LIST2||p.command==pmlmrim::CONTACT_LIST_ACK){
  char folder[MAX_PATH]={};if(GetTempPathA(MAX_PATH,folder)){
   std::string path(folder);path+="PMLMRIM-roster.txt";
   FILE* fp=nullptr;if(fopen_s(&fp,path.c_str(),"a")==0&&fp){
    fprintf(fp,"PACKET: command=0x%04X bytes=%u\n",p.command,(unsigned)p.body.size());fclose(fp);
   }
  }
 }
 try{
 if(p.command==pmlmrim::FILE_TRANSFER){
  HandleIncomingFileOffer(pmlmrim::parseFileOffer(p));
  return;
 }
 if(p.command==pmlmrim::FILE_TRANSFER_ACK){
  HandleFileOfferAck(pmlmrim::parseFileOfferAck(p));
  return;
 }
 if(p.command==pmlmrim::USER_BLOG_STATUS) {
  const auto entry=pmlmrim::parseBlogUpdate(p);
  debugLogA("MRIM microblog: USER_BLOG_STATUS received seq=%u units=%u",p.sequence,(unsigned)entry.text.size());
  { mir_cslock lock(m_csBlog);
    m_microblogEntries.push_back({entry.sender,entry.text,entry.postId,entry.timestamp});
    if (m_microblogEntries.size()>25) m_microblogEntries.erase(m_microblogEntries.begin());
  }
  auto c=FindContact(entry.sender.c_str());
  if(c) setWString(c,"LastMicroblog",entry.text.c_str());
  return;
 }
 if(p.command==pmlmrim::HELLO_ACK){auto ack=pmlmrim::parseHelloAck(p);m_pingInterval = 5u; if (ack.pingSeconds > 0) { unsigned interval = ack.pingSeconds / 2u; if (interval < 3u) interval = 3u; if (interval > 10u) interval = 10u; m_pingInterval = interval; }debugLogA("MRIM server ping interval=%u, sending every %u seconds",ack.pingSeconds,m_pingInterval);auto email=getMStringA("Email");ResetRosterTracking(DeleteQueueKey());auto password=getMStringA("Password");const auto uri=getMStringA("XStatusRequestedUri");
 const auto title=getMStringA("XStatusRequestedTitle");
 const auto message=getMStringA("XStatusRequestedMessage");
 const bool extended = !uri.IsEmpty() && MrimIsSupportedXStatus(uri.c_str());
 SendPacket(pmlmrim::makeLogin(++m_seq,email.c_str(),password.c_str(),
  extended ? 4u : ToMrimStatus(m_iDesiredStatus),
  extended ? uri.c_str() : "",
  extended ? (m_chatEnabled?pmlmrim::utf8ToMrimUnicode(title.c_str()):pmlmrim::utf8ToMrimText(title.c_str())) : std::string(),
  extended ? (m_chatEnabled?pmlmrim::utf8ToMrimUnicode(message.c_str()):pmlmrim::utf8ToMrimText(message.c_str())) : std::string(),m_chatEnabled?20:15));return;}
 if(p.command==pmlmrim::LOGIN_ACK){MrimX86Trace("LOGIN_ACK (not roster confirmation)");m_online=true;int old=m_iStatus;m_iStatus=m_iDesiredStatus;ProtoBroadcastAck(0,ACKTYPE_STATUS,ACKRESULT_SUCCESS,(HANDLE)old,m_iStatus);return;}
 if(p.command==pmlmrim::LOGIN_REJ){debugLogA("MRIM login rejected: %s",pmlmrim::parseLoginRejection(p).c_str());ProtoBroadcastAck(0,ACKTYPE_LOGIN,ACKRESULT_FAILED,nullptr,LOGINERR_WRONGPASSWORD);m_stop=true;return;}
 if(p.command==pmlmrim::CONTACT_LIST2 || p.command==pmlmrim::CONTACT_LIST_ACK){
  MrimX86Trace("ROSTER parse BEFORE",p.command);auto contacts=pmlmrim::parseRoster(p);MrimX86Trace("ROSTER parsed",(unsigned)contacts.size());unsigned count=0;debugLogA("MRIM roster: parsed=%u body=%u command=0x%04X",(unsigned)contacts.size(),(unsigned)p.body.size(),p.command);
  TrackRoster(contacts);
  for(const auto& entry:contacts){
   if((entry.flags&pmlmrim::CONTACT_FLAG_REMOVED)||SuppressRosterContact(entry.email))continue;
   if(m_chatEnabled && pmlmrim::isChatAddress(entry.email)){if(!(entry.flags&1u))EnsureChat(entry.email,entry.nickname);continue;}
   MrimX86Trace("EnsureContact BEFORE");
   MCONTACT c=EnsureContact(entry.email.c_str());
   MrimX86Trace(c?"EnsureContact OK":"EnsureContact FAILED");
   if(!c)continue;
   MrimX86Trace(Proto_GetBaseAccountName(c) && !mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName) ? "Contact ACCOUNT BIND OK" : "Contact ACCOUNT BIND FAILED");
   // Server roster contacts are permanent; older versions created hidden/temporary contacts.
   MrimX86Trace("Contact PutOnList BEFORE");
   Contact::PutOnList(c);
   MrimX86Trace("Contact PutOnList AFTER");
   Contact::Hide(c,false);
   db_unset(c,"CList","NotOnList");db_unset(c,"CList","Hidden");
   debugLogA("MRIM roster contact: %s flags=0x%08X status=%u",entry.email.c_str(),entry.flags,entry.status);
   // Legacy roster has no reliable status field. Do not overwrite an online
   // USER_STATUS notification with OFFLINE during initial roster import.
   // Do not replace an already received online presence with a stale OFFLINE
   // snapshot from the roster (delivery ordering differs between servers).
   const WORD oldIconStatus = getWord(c,"Status",ID_STATUS_OFFLINE);
   const BYTE oldIconActive = getByte(c,"XStatusActive",0);
   const auto oldIconUri = getMStringA(c,"XStatusUri");
   const int incomingStatus=ToMirandaStatus(entry.status);
   if(incomingStatus!=ID_STATUS_OFFLINE || getWord(c,"Status",ID_STATUS_OFFLINE)==ID_STATUS_OFFLINE)
    setWord(c,"Status",incomingStatus);
   const bool validX = entry.status == 4u && MrimIsSupportedXStatus(entry.xstatusUri);
   setByte(c, "XStatusActive", validX ? 1 : 0);
   if (validX) {
    setString(c,"XStatusUri",entry.xstatusUri.c_str());
    auto title = ptrW(mir_utf8decodeW(entry.xstatusTitle.c_str()));
    auto detail = ptrW(mir_utf8decodeW(entry.xstatusDescription.c_str()));
    const wchar_t *visible = detail && *detail ? detail.get() : title.get();
    if (title && *title) setWString(c,"XStatusName",title);
    else db_unset(c,m_szModuleName,"XStatusName");
    if (visible && *visible) {
     setWString(c,"StatusMsg",visible);
     setWString(c,"XStatusMsg",visible);
     db_set_ws(c,"CList","StatusMsg",visible);
    } else {
     db_unset(c,m_szModuleName,"StatusMsg");
     db_unset(c,m_szModuleName,"XStatusMsg");
     db_unset(c,"CList","StatusMsg");
    }
   } else {
    db_unset(c,m_szModuleName,"XStatusUri");
    db_unset(c,m_szModuleName,"XStatusName");
    db_unset(c,m_szModuleName,"XStatusMsg");
    // Plain presence text is independent of the X-status icon.
    if (entry.status!=pmlmrim::OFFLINE && (!entry.xstatusDescription.empty() || !entry.xstatusTitle.empty())) {
     const auto& ordinaryText=entry.xstatusDescription.empty()?entry.xstatusTitle:entry.xstatusDescription;
     auto detail=ptrW(mir_utf8decodeW(ordinaryText.c_str()));
     if(detail && *detail) {setWString(c,"StatusMsg",detail);db_set_ws(c,"CList","StatusMsg",detail);}
     else {db_unset(c,m_szModuleName,"StatusMsg");db_unset(c,"CList","StatusMsg");}
    } else {db_unset(c,m_szModuleName,"StatusMsg");db_unset(c,"CList","StatusMsg");}
   }
   ApplyXStatusIcon(c);
   if (oldIconStatus != getWord(c,"Status",ID_STATUS_OFFLINE) || oldIconActive != getByte(c,"XStatusActive",0) || mir_strcmp(oldIconUri.c_str(), getMStringA(c,"XStatusUri").c_str())) { MrimX86Trace("XICON dispatch (x86 isolated)"); ApplyXStatusIcon(c); }
   if(!entry.nickname.empty())setWString(c,"Nick",ptrW(mir_utf8decodeW(entry.nickname.c_str())));
   // x86 group fix: use a stable Unicode name and a group handle.
   // Do not call Clist_SetGroup() or write CList/Group directly: the old x86
   // path could trigger mir_core!replaceStrW access violations.
   // CONTACT_LIST_ACK has no decoded group-name mapping yet; preserve the
   // existing local group for those records instead of inventing one.
   MrimX86Trace("GROUP name check",entry.group);
#if defined(_M_IX86)
   // Safety isolation: preserve any existing group; never touch the list APIs
   // from the MRIM network thread until the actual crash site is identified.
   MrimX86Trace("GROUP sync postponed on x86",entry.group);
#else
   if (!entry.groupName.empty()) {
    auto decoded=ptrW(mir_utf8decodeW(entry.groupName.c_str()));
    if (decoded && *decoded) {
     std::wstring stableName(decoded.get());
     // Reject invalid CList paths and control characters; cap allocations.
     bool good=stableName.size()<=128;
     for(wchar_t ch:stableName)
      if (ch < 0x20 || ch == L'\\' || ch == L'/') { good=false; break; }
     if (good) {
      debugLogA("MRIM GROUP_FIX GroupExists BEFORE id=%u",entry.group);
      MrimX86Trace("GROUP Exists BEFORE",entry.group);
      MGROUP target=Clist_GroupExists(stableName.c_str());
      MrimX86Trace(target?"GROUP Exists FOUND":"GROUP Exists MISSING",entry.group);
      if (!target) {
       debugLogA("MRIM GROUP_FIX GroupCreate BEFORE id=%u",entry.group);
       MrimX86Trace("GROUP Create BEFORE",entry.group);
       target=Clist_GroupCreate(0,stableName.c_str());
       MrimX86Trace(target?"GROUP Create OK":"GROUP Create FAILED",entry.group);
       debugLogA("MRIM GROUP_FIX GroupCreate %s",target?"OK":"FAILED");
      }
      if (target) {
       MrimX86Trace("GROUP GetCurrent BEFORE",entry.group);
       ptrW oldName(Clist_GetGroup(c));
       MrimX86Trace("GROUP GetCurrent AFTER",entry.group);
       if (!oldName || mir_wstrcmp(oldName,stableName.c_str())!=0) {
        debugLogA("MRIM GROUP_FIX ContactChangeGroup BEFORE id=%u",entry.group);
        MrimX86Trace("GROUP Change BEFORE",entry.group);
        int rc=Clist_ContactChangeGroup(c,target);
        MrimX86Trace("GROUP Change AFTER",(unsigned)rc);
        debugLogA("MRIM GROUP_FIX ContactChangeGroup result=%d",rc);
       }
      }
     }
     else debugLogA("MRIM GROUP_FIX skipped invalid server group name");
    }
   }
#endif // _M_IX86: group API calls postponed
   // These values are locally available from CONTACT_LIST2. The server does
   // not supply birthday, gender, first name or surname in this packet.
   setString(c,"e-mail",entry.email.c_str());
   setString(c,"Email",entry.email.c_str());
   ++count; MrimX86Trace("ROSTER contact imported",count);
  }
  unsigned totalDb=0; for (auto& existing : AccContacts()) { (void)existing; ++totalDb; }
  debugLogA("MRIM roster imported %u/%u; account database contains %u contacts",count,(unsigned)contacts.size(),totalDb);
  WriteRosterDiagnostics((unsigned)contacts.size(),count,totalDb,(unsigned)p.body.size());MrimX86Trace("ROSTER completed",count);return;
 }
 if(p.command==pmlmrim::ANKETA_INFO){
  PendingSearch search = {};
  bool isSearch = false;
  { mir_cslock lock(m_csPending);
    auto it = m_pendingSearches.find(p.sequence);
    if (it != m_pendingSearches.end()) {
     search = it->second; m_pendingSearches.erase(it); isSearch = true;
    }
  }
  if (isSearch) {
   try {
    const auto result = pmlmrim::parseProfileResponse(p);
    debugLogA("MRIM SEARCH: ANKETA_INFO seq=%u status=%u fields=%u",p.sequence,result.status,(unsigned)result.fields.size());
    if (result.status == 1 && !result.fields.empty()) {
     // The requested address is the search identity. The response provides
     // optional profile fields; retain them until the synchronous ACK returns.
     std::wstring nick, first, last;
     auto value = [&](const char* key) -> std::wstring {
      auto it = result.fields.find(key);
      if (it == result.fields.end() || it->second.empty()) return {};
      auto wide = ptrW(mir_utf8decodeW(it->second.c_str()));
      return wide ? std::wstring(wide.get()) : std::wstring();
     };
     nick = value("Nickname"); first = value("FirstName"); last = value("LastName");
     PROTOSEARCHRESULT psr = {};
     psr.cbSize = sizeof(psr); psr.flags = PSR_UNICODE;
     psr.id.w = const_cast<wchar_t*>(search.email.c_str());
     psr.email.w = const_cast<wchar_t*>(search.email.c_str());
     if (!nick.empty()) psr.nick.w = const_cast<wchar_t*>(nick.c_str());
     if (!first.empty()) psr.firstName.w = const_cast<wchar_t*>(first.c_str());
     if (!last.empty()) psr.lastName.w = const_cast<wchar_t*>(last.c_str());
     ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_DATA,search.handle,(LPARAM)&psr);
     ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_SUCCESS,search.handle,0);
    }
    else if (result.status == 0 || (result.status == 1 && result.fields.empty())) {
     // A valid empty result: finish normally but do not claim a match.
     ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_SUCCESS,search.handle,0);
    }
    else ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_FAILED,search.handle,0);
   }
   catch (const std::exception& e) {
    debugLogA("MRIM SEARCH: malformed reply seq=%u: %s",p.sequence,e.what());
    ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_FAILED,search.handle,0);
   }
   return;
  }

  MCONTACT c=0;
  {mir_cslock lock(m_csPending);auto it=m_pendingProfiles.find(p.sequence);if(it!=m_pendingProfiles.end()){c=it->second;m_pendingProfiles.erase(it);}}
  if(!c){debugLogA("MRIM ANKETA_INFO unmatched seq=%u",p.sequence);return;}
  auto result=pmlmrim::parseProfileResponse(p);
  if(result.status!=1 || result.fields.empty()){debugLogA("MRIM profile: status=%u fields=%u",result.status,(unsigned)result.fields.size());ProtoBroadcastAsync(c,ACKTYPE_GETINFO,ACKRESULT_FAILED,(HANDLE)1,0);return;}
  const struct {const char* remote;const char* local;} mappings[]={
   {"Username","UserName"},{"Nickname","Nick"},{"FirstName","FirstName"},
   {"LastName","LastName"},{"Sex","Gender"},{"Birthday","BirthDate"},
   {"Location","Location"},{"Phone","Phone"},{"city_id","City"},
   {"country_id","Country"}
  };
  for(const auto& m:mappings){auto it=result.fields.find(m.remote);if(it!=result.fields.end()&&!it->second.empty()){
   auto wide=ptrW(mir_utf8decodeW(it->second.c_str()));if(wide)setWString(c,m.local,wide);
  }}
  debugLogA("MRIM profile loaded: %u fields",(unsigned)result.fields.size());
  ProtoBroadcastAsync(c,ACKTYPE_GETINFO,ACKRESULT_SUCCESS,(HANDLE)1,0);
  return;
 }
 if(p.command==pmlmrim::MODIFY_CONTACT_ACK){HandleRosterDeleteAck(p);return;}
 if(p.command==pmlmrim::ADD_CONTACT_ACK){
  HandleRosterAddAck(p);
  std::string title,join;{mir_cslock l(m_csPending);auto it=m_chatCreates.find(p.sequence);if(it!=m_chatCreates.end()){title=it->second;m_chatCreates.erase(it);}auto j=m_chatJoins.find(p.sequence);if(j!=m_chatJoins.end()){join=j->second;m_chatJoins.erase(j);}}
  if(!join.empty()&&p.body.size()>=8&&p.body[0]==0&&p.body[1]==0&&p.body[2]==0&&p.body[3]==0){EnsureChat(join);}
  if(!title.empty()){auto room=pmlmrim::parseChatAddAck(p);if(!room.empty())EnsureChat(room,title);else debugLogA("MRIM conference creation rejected seq=%u",p.sequence);}
  debugLogA("MRIM ADD_CONTACT_ACK seq=%u",p.sequence);return;}
 if(p.command==pmlmrim::USER_STATUS){
  const auto s=pmlmrim::parseStatusUpdate(p);
  if(m_chatEnabled && pmlmrim::isChatAddress(s.email))return;
  if(SuppressRosterContact(s.email))return;
  auto c=EnsureContact(s.email.c_str());
  if(c){
   const WORD oldIconStatus = getWord(c,"Status",ID_STATUS_OFFLINE);
   const BYTE oldIconActive = getByte(c,"XStatusActive",0);
   const auto oldIconUri = getMStringA(c,"XStatusUri");
   setWord(c,"Status",ToMirandaStatus(s.status));
   // Tipper reads the protocol's MirVer string (also available as
   // %raw:/MirVer%). Only advertise a client when MRIM actually supplied it.
   // Remove stale versions when a peer disconnects or sends no User-Agent.
   if(s.status != 0 && !s.userAgent.empty()) {
    // parseStatusUpdate has already decoded MRIM CP1251 to UTF-8.
    std::string agent;
    for(unsigned char ch : s.userAgent) {
     if(ch < 0x20 || ch == 0x7f) continue;
     agent.push_back(static_cast<char>(ch));
     if(agent.size() >= 160) break;
    }
    if(!agent.empty()) {
     auto wide=ptrW(mir_utf8decodeW(agent.c_str()));
     if(wide && *wide) setWString(c,"MirVer",wide);
     else db_unset(c,m_szModuleName,"MirVer");
    } else db_unset(c,m_szModuleName,"MirVer");
   } else db_unset(c,m_szModuleName,"MirVer");
   debugLogA("MRIM client: peer=%s agent=%s", s.email.c_str(), s.userAgent.empty()?"(not sent)":s.userAgent.c_str());
   const bool validX = s.status == 4u && MrimIsSupportedXStatus(s.xstatusUri);
   setByte(c, "XStatusActive", validX ? 1 : 0);
   if (validX) {
    setString(c,"XStatusUri",s.xstatusUri.c_str());
    auto title = ptrW(mir_utf8decodeW(s.xstatusTitle.c_str()));
    auto detail = ptrW(mir_utf8decodeW(s.xstatusDescription.c_str()));
    const wchar_t *visible = detail && *detail ? detail.get() : title.get();
    if (title && *title) setWString(c,"XStatusName",title);
    else db_unset(c,m_szModuleName,"XStatusName");
    if (visible && *visible) {
     setWString(c,"StatusMsg",visible);
     setWString(c,"XStatusMsg",visible);
     db_set_ws(c,"CList","StatusMsg",visible);
    } else {
     db_unset(c,m_szModuleName,"StatusMsg");
     db_unset(c,m_szModuleName,"XStatusMsg");
     db_unset(c,"CList","StatusMsg");
    }
   } else {
    db_unset(c,m_szModuleName,"XStatusUri");
    db_unset(c,m_szModuleName,"XStatusName");
    db_unset(c,m_szModuleName,"XStatusMsg");
    // Plain presence text is independent of the X-status icon.
    if (s.status!=pmlmrim::OFFLINE && (!s.xstatusDescription.empty() || !s.xstatusTitle.empty())) {
     const auto& ordinaryText=s.xstatusDescription.empty()?s.xstatusTitle:s.xstatusDescription;
     auto detail=ptrW(mir_utf8decodeW(ordinaryText.c_str()));
     if(detail && *detail) {setWString(c,"StatusMsg",detail);db_set_ws(c,"CList","StatusMsg",detail);}
     else {db_unset(c,m_szModuleName,"StatusMsg");db_unset(c,"CList","StatusMsg");}
    } else {db_unset(c,m_szModuleName,"StatusMsg");db_unset(c,"CList","StatusMsg");}
   }
   ApplyXStatusIcon(c);
   if (oldIconStatus != getWord(c,"Status",ID_STATUS_OFFLINE) || oldIconActive != getByte(c,"XStatusActive",0) || mir_strcmp(oldIconUri.c_str(), getMStringA(c,"XStatusUri").c_str())) { MrimX86Trace("XICON dispatch (x86 isolated)"); ApplyXStatusIcon(c); }
  }
  debugLogA("MRIM presence applied: status=0x%X, xstatus=%s",s.status,s.xstatusUri.c_str());
  return;
 }
 if(p.command==pmlmrim::MESSAGE_STATUS){
  if(p.body.size()<4){debugLogA("MRIM MESSAGE_STATUS missing status code");return;}
  uint32_t status=uint32_t(p.body[0])|(uint32_t(p.body[1])<<8)|(uint32_t(p.body[2])<<16)|(uint32_t(p.body[3])<<24);
  MCONTACT recipient=0;bool found=false;
  {mir_cslock l(m_csPending);auto it=m_pendingMessages.find(p.sequence);if(it!=m_pendingMessages.end()){recipient=it->second;m_pendingMessages.erase(it);found=true;}}
  debugLogA("MRIM MESSAGE_STATUS seq=%u code=0x%08X matched=%d",p.sequence,status,found?1:0);
  if(found)ProtoBroadcastAsync(recipient,ACKTYPE_MESSAGE,status==0?ACKRESULT_SUCCESS:ACKRESULT_FAILED,(HANDLE)(INT_PTR)p.sequence,status==0?0:(LPARAM)TranslateT("MRIM server rejected message"));
  return;
 }
 if(p.command==pmlmrim::AUTHORIZE_ACK){
  // Server acknowledged a grant from a peer. Keep the contact's auth state in sync.
  if(p.body.size()>=4){
   size_t len=(size_t)p.body[0]|((size_t)p.body[1]<<8)|((size_t)p.body[2]<<16)|((size_t)p.body[3]<<24);
   if(len>0 && len<=p.body.size()-4){
    std::string email((const char*)p.body.data()+4,len);
    auto c=FindContact(email.c_str());
    if(c) {setByte(c,"Auth",0);debugLogA("MRIM authorized by %s",email.c_str());}
   }
  }
  return;
 }
 if(p.command==pmlmrim::MESSAGE_ACK){
  MrimX86Trace("MESSAGE parse BEFORE",p.command);
  auto m=pmlmrim::parseIncomingMessage(p);
  if(m.hasChat || (m_chatEnabled && pmlmrim::isChatAddress(m.sender))){
   if(m_chatEnabled && pmlmrim::isChatAddress(m.sender))HandleChat(m);
   if(!(m.flags&4u))SendPacket(pmlmrim::makeMessageReceived(++m_seq,m.id,m.sender,p.minor>=20));return;
  }
  MrimX86Trace("MESSAGE parsed",(unsigned)m.text.size());
  debugLogA("MRIM incoming: id=%u flags=0x%08X sender=%s textBytes=%u rtfBytes=%u utf8Bytes=%u",m.id,m.flags,m.sender.c_str(),(unsigned)m.rawTextBytes,(unsigned)m.rawRtfBytes,(unsigned)m.text.size());
  // MRIM NOTIFY (0x400) is typing activity, never a chat message.
  if(m.flags&0x400u){
   auto c=FindContact(m.sender.c_str());
   if(c)CallService(MS_PROTO_CONTACTISTYPING,c,10);
   SendPacket(pmlmrim::makeMessageReceived(++m_seq,m.id,m.sender));
   return;
  }
  // MRIM MESSAGE_FLAG_AUTHORIZE (0x08): a real authorization request,
  // not a chat message. Emit Miranda's native event so the user can approve.
  if (m.flags & 0x00000008u) {
   if (!m.sender.empty() && m.sender.find('@') != std::string::npos) {
    MCONTACT c=FindContact(m.sender.c_str());
    if (!c) {
#ifdef DBAC_NOTINLIST
     c=db_add_contact(m_szModuleName, DBAC_NOTINLIST);
#else
     c=db_add_contact(); if(c) Proto_AddToContact(c,m_szModuleName);
#endif
     if (c) {
      setString(c,"Email",m.sender.c_str());
      setString(c,"e-mail",m.sender.c_str());
      setWord(c,"Status",ID_STATUS_OFFLINE);
#ifndef DBAC_NOTINLIST
      db_set_b(c,"CList","NotOnList",1);
#endif
     }
    }
    if (c) {
     setByte(c,"Grant",1);
     DB::AUTH_BLOB blob(c,m.sender.c_str(),"","",m.sender.c_str(),m.text.c_str());
     DB::EventInfo dbei;
     dbei.iTimestamp=(uint32_t)time(nullptr);
     dbei.eventType=EVENTTYPE_AUTHREQUEST;
     dbei.flags=DBEF_UTF;
     dbei.szModule=m_szModuleName;
     dbei.cbBlob=blob.size();
     dbei.pBlob=blob;
     Proto_AuthRecv(m_szModuleName,dbei);
     debugLogA("MRIM incoming authorization request from %s",m.sender.c_str());
    }
   }
   SendPacket(pmlmrim::makeMessageReceived(++m_seq,m.id,m.sender));
   return;
  }
  // MRIM AUTHORIZE_ACK (0x1021) is handled as a separate packet below.
  // Service notifications and empty bodies must not create blank chat entries.
  // Still acknowledge them, so the server does not resend them.
  if(!m.text.empty()){
   auto c=EnsureContact(m.sender.c_str());
   MrimX86Trace(c ? "MESSAGE contact OK" : "MESSAGE contact FAILED");
   if(c){DB::EventInfo dbei;dbei.iTimestamp=(uint32_t)time(nullptr);dbei.eventType=EVENTTYPE_MESSAGE;dbei.flags=DBEF_UTF;dbei.szModule=m_szModuleName;dbei.cbBlob=(uint32_t)m.text.size()+1;dbei.pBlob=const_cast<char*>(m.text.c_str());
    MrimX86Trace("MESSAGE db_event_add BEFORE");
    MEVENT ev=db_event_add(c,&dbei);
    MrimX86Trace(ev ? "MESSAGE db_event_add OK" : "MESSAGE db_event_add FAILED");}
  }else debugLogA("MRIM ignored empty incoming body (flags=0x%08X, rawTextBytes=%u)",m.flags,(unsigned)m.rawTextBytes);
  SendPacket(pmlmrim::makeMessageReceived(++m_seq,m.id,m.sender));return;
 }
 }catch(const std::exception& e){
  MrimX86Trace("PACKET exception",p.command);
  debugLogA("MRIM packet processing error: cmd=0x%08X bytes=%u error=%s",p.command,(unsigned)p.body.size(),e.what());
  if(p.command==pmlmrim::CONTACT_LIST2 || p.command==pmlmrim::CONTACT_LIST_ACK){
   char folder[MAX_PATH]={};if(GetTempPathA(MAX_PATH,folder)){
    std::string path(folder);path+="PMLMRIM-roster.txt";
    FILE* fp=nullptr;if(fopen_s(&fp,path.c_str(),"a")==0&&fp){
     fprintf(fp,"ROSTER PARSE ERROR: %s (bytes=%u)\n",e.what(),(unsigned)p.body.size());fclose(fp);
    }
   }
  }
 }
}
void CMrimProto::ServerThread(void*){
 ResetRosterTracking();
 m_chatEnabled=getByte("EnableConferences",0)!=0;
 T2Utf host(m_server);int port=m_port;if(port<1||port>65535)port=2041;
 // Native MRIM port is normally 2041; port 2042 is a text redirector,
 // NOT an MRIM socket. The redirector sends "host:port\n" then closes.
 HNETLIBCONN conn = nullptr;
 if (!m_stop && port != 2042) {
  debugLogA("MRIM direct TCP: %s:%d",host.get(),port);
  conn=Netlib_OpenConnection(m_hNetlibUser,host,port,8);
 }
 if (!conn && !m_stop) {
  HNETLIBCONN redirect=Netlib_OpenConnection(m_hNetlibUser,host,2042,5);
  if (redirect) {
   char buffer[256] = {};
   const int got=Netlib_Recv(redirect,buffer,sizeof(buffer)-1,0);
   Netlib_CloseHandle(redirect);
   if (got > 0 && got < int(sizeof(buffer))) {
    std::string targetHost;
    int redirectedPort=0;
    if (pmlmrim::ParseRedirectTarget(std::string(buffer,buffer+got),targetHost,redirectedPort)) {
     debugLogA("MRIM redirector target: %s:%d",targetHost.c_str(),redirectedPort);
     conn=Netlib_OpenConnection(m_hNetlibUser,targetHost.c_str(),redirectedPort,8);
    } else debugLogA("MRIM redirector reply invalid");
   }
  }
 }
 // Fallback to alternate native MRIM ports; never send HELLO to 2042.
 if (!conn && !m_stop) {
  const int fallbackPorts[] = {2041,2043};
  for(int other: fallbackPorts) {
   if(other==port) continue;
   debugLogA("MRIM fallback TCP: %s:%d",host.get(),other);
   conn=Netlib_OpenConnection(m_hNetlibUser,host,other,8);
   if(conn) break;
  }
 }
 if(!conn){debugLogA("MRIM connect failed: %s:%d",host.get(),port);ProtoBroadcastAck(0,ACKTYPE_LOGIN,ACKRESULT_FAILED,nullptr,LOGINERR_NONETWORK);}
 else{
 {mir_cslock l(m_csSend);m_hConn=conn;}
 try{
 SendPacket(pmlmrim::makeHello(++m_seq,m_chatEnabled?20:15));
 pmlmrim::Bytes pending;time_t lastPing=time(nullptr);
 while(!m_stop){
 NETLIBSELECT sel={};sel.dwTimeout=1000;sel.hReadConns[0]=conn;
 int ready=Netlib_Select(&sel);if(ready<0){debugLogA("MRIM Netlib_Select error, closing connection");break;}
 if(m_online&&time(nullptr)-lastPing>=m_pingInterval){if(!SendPacket(pmlmrim::makePing(++m_seq,m_chatEnabled?20:15)))break;lastPing=time(nullptr);}
 // Complete orphaned searches even when this server never sends ANKETA_INFO.
 {
  std::vector<HANDLE> expired;
  { mir_cslock lock(m_csPending);
    for (auto it = m_pendingSearches.begin(); it != m_pendingSearches.end();) {
     if ((DWORD)(GetTickCount() - it->second.started) >= 15000u) {
      expired.push_back(it->second.handle); it = m_pendingSearches.erase(it);
     }
     else ++it;
    }
  }
  for (HANDLE handle : expired) {
   debugLogA("MRIM SEARCH: timed out waiting for ANKETA_INFO");
   ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_FAILED,handle,0);
  }
 }
 if(ready==0)continue;
 char buf[8192];int n=Netlib_Recv(conn,buf,sizeof(buf),0);MrimX86Trace("Netlib_Recv bytes",n>0?(unsigned)n:0);if(n<=0){debugLogA("MRIM Netlib_Recv returned %d, closing connection",n);break;}pending.insert(pending.end(),buf,buf+n);
 pmlmrim::Packet packet;while(pmlmrim::decodeOne(pending,packet)){HandlePacket(packet);if(m_stop)break;}

 }
 }catch(const std::exception& e){debugLogA("MRIM session error: %s",e.what());}
 {mir_cslock l(m_csSend);if(m_hConn==conn){m_hConn=nullptr;Netlib_CloseHandle(conn);}}
 }
 {
  std::map<uint32_t,MCONTACT> pending;
  {mir_cslock l(m_csPending);pending.swap(m_pendingMessages);}
  for(const auto& item:pending)ProtoBroadcastAsync(item.second,ACKTYPE_MESSAGE,ACKRESULT_FAILED,(HANDLE)(INT_PTR)item.first,(LPARAM)TranslateT("MRIM disconnected before delivery confirmation"));
 }
 {
  std::vector<HANDLE> interrupted;
  { mir_cslock lock(m_csPending);
    for (const auto& item : m_pendingSearches) interrupted.push_back(item.second.handle);
    m_pendingSearches.clear();
    m_pendingProfiles.clear();m_chatCreates.clear();m_chatJoins.clear();
  }
  for (HANDLE handle : interrupted)
   ProtoBroadcastAck(0,ACKTYPE_SEARCH,ACKRESULT_FAILED,handle,0);
 }
 m_online=false;
 StopFileTransfers();
 ResetRosterTracking();Chat_Control(m_szModuleName,SESSION_OFFLINE);int old=m_iStatus;m_iStatus=m_iDesiredStatus=ID_STATUS_OFFLINE;setAllContactStatuses(ID_STATUS_OFFLINE);
 for (auto &c : AccContacts()) { if(getByte(c,"ChatRoom",0))continue;setByte(c, "XStatusActive", 0); ApplyXStatusIcon(c); }
 if(old!=ID_STATUS_OFFLINE)ProtoBroadcastAck(0,ACKTYPE_STATUS,ACKRESULT_SUCCESS,(HANDLE)old,m_iStatus);
}
