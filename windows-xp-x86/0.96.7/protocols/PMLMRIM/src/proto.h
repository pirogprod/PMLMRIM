#pragma once
#include <map>
#include <set>
#include <atomic>
#include <string>
#include <memory>
#include <vector>
#include "mrim_file_stream.h"

// Shared between proto.cpp (definition) and server.cpp (status parser).
bool MrimIsSupportedXStatus(const std::string& uri);
class CMrimProto : public PROTO<CMrimProto>
{
 friend class CMrimAccountDlg;
 HNETLIBCONN m_hConn = nullptr;
 mir_cs m_csSend;
 mir_cs m_csAvatar;
 std::set<MCONTACT> m_avatarPending;
 void __cdecl AvatarWorker(void*);
 INT_PTR MIR_CDECL OnAvatarCaps(WPARAM, LPARAM);
 INT_PTR MIR_CDECL OnGetAvatarInfo(WPARAM, LPARAM);
 std::atomic<bool> m_stop{false};
 bool m_online = false;
 unsigned m_pingInterval = 5;
 std::atomic<uint32_t> m_seq{1};
 mir_cs m_csPending;
 // A transfer is referenced by its MRIM id and its Miranda process handle.
 struct FileNegotiation {
  MCONTACT contact = 0;
  uint32_t id = 0;
  std::string peer, addresses;
  std::vector<pmlmrim::TransferItem> files;
  std::vector<std::wstring> paths;
  std::wstring directory;
  std::atomic<bool> cancelled{false}, accepted{false}, denied{false};
  bool incoming = false;
  uintptr_t listener = 0;
  std::atomic<uintptr_t> socket{0};
 };
 mir_cs m_csFile;
 std::map<uintptr_t, std::shared_ptr<FileNegotiation>> m_fileNegotiations;
 void __cdecl FileWorker(void*);
 void StopFileTransfers();
 void HandleIncomingFileOffer(const pmlmrim::FileOffer&);
 void HandleFileOfferAck(const pmlmrim::FileOfferAck&);
 std::map<uint32_t, MCONTACT> m_pendingMessages;
 std::map<uint32_t, MCONTACT> m_pendingProfiles;
 // One entry per real MRIM WP_REQUEST. Guarded by m_csPending.
 struct PendingSearch { HANDLE handle; std::wstring email; DWORD started; };
 std::map<uint32_t, PendingSearch> m_pendingSearches;

 bool m_chatEnabled=false; // fixed at connection start
 HGENMENU m_hRetryAuthMenu=nullptr, m_hCreateChatMenu=nullptr, m_hJoinChatMenu=nullptr;
 SESSION_INFO* EnsureChat(const std::string&,const std::string& = {},bool request=true);
 void HandleChat(const pmlmrim::IncomingMessage&);
 int __cdecl OnChatEvent(WPARAM,LPARAM);
 int __cdecl OnPreBuildContactMenu(WPARAM,LPARAM);
 INT_PTR __cdecl OnRetryAuth(WPARAM,LPARAM);
 INT_PTR __cdecl OnCreateChat(WPARAM,LPARAM);
 INT_PTR __cdecl OnJoinChat(WPARAM,LPARAM);
 std::map<uint32_t,std::string> m_chatCreates, m_chatJoins;
 HGENMENU m_hXStatusMenu = nullptr;
 HGENMENU m_hMicroblogMenu = nullptr;
 INT_PTR __cdecl OnPublishMicroblog(WPARAM, LPARAM);
 INT_PTR __cdecl OnShowMicroblogs(WPARAM, LPARAM);
 struct MicroblogEntry { std::string sender; std::wstring text; uint64_t id; uint32_t when; };
 mir_cs m_csBlog;
 std::vector<MicroblogEntry> m_microblogEntries;
 std::wstring m_xStatusMenuLabel;
 void EnsureXStatusMenu();
 void ApplyXStatusIcon(MCONTACT);
 static int __cdecl RebuildXStatusIcons(WPARAM, LPARAM);
public:
 // Extra-icon callback is also invoked from the x86 GUI dispatcher window.
 static int __cdecl ApplyXStatusIcons(WPARAM, LPARAM);
private:
 int __cdecl OnPreBuildStatusMenu(WPARAM, LPARAM);
 INT_PTR __cdecl OnChooseXStatus(WPARAM, LPARAM);
 int __cdecl OnUserInfoInit(WPARAM,LPARAM);
 void __cdecl ServerThread(void*);
 void Shutdown();
 void __cdecl ProfileRequestThread(void*);
 bool SendPacket(const pmlmrim::Bytes&);
 void HandlePacket(const pmlmrim::Packet&);
 mir_cs m_csRoster;
 bool m_rosterReady=false;
 std::string m_rosterQueueKey;
 std::map<std::string,pmlmrim::RosterContact> m_serverRoster;
 std::map<uint32_t,std::string> m_rosterAdds,m_rosterDeletes;
 std::set<std::string> m_deletedThisSession,m_removedOnServer;
 std::string DeleteQueueKey();
 std::set<std::string> ReadDeleteQueue(const std::string&);
 bool WriteDeleteQueue(const std::string&,const std::set<std::string>&);
 void ResetRosterTracking(const std::string& = {});
 void TrackRoster(const std::vector<pmlmrim::RosterContact>&);
 bool SuppressRosterContact(const std::string&);
 void SendQueuedDelete(const std::string&);
 void HandleRosterAddAck(const pmlmrim::Packet&);
 void HandleRosterDeleteAck(const pmlmrim::Packet&);
 MCONTACT FindContact(const char*);
 MCONTACT EnsureContact(const char*);
 int ToMirandaStatus(uint32_t);
 uint32_t ToMrimStatus(int);
public:
 CMrimProto(const char*,const wchar_t*);
 ~CMrimProto();
 CMOption<wchar_t*> m_server;
 CMOption<int> m_port;
 // Separate legacy MRIM avatar (obraz) server.
 CMOption<wchar_t*> m_avatarServer;
 CMOption<int> m_avatarPort;
 MCONTACT AddToList(int,PROTOSEARCHRESULT*) override;
 bool OnContactDeleted(MCONTACT,uint32_t flags) override;
 HANDLE SearchBasic(const wchar_t*) override;
 HANDLE SearchByEmail(const wchar_t*) override;
 INT_PTR GetCaps(int,MCONTACT = 0) override;
 int SendMsg(MCONTACT,MEVENT,const char*) override;
 HANDLE SendFile(MCONTACT, const wchar_t*, wchar_t**) override;
 HANDLE FileAllow(MCONTACT, HANDLE, const wchar_t*) override;
 int FileDeny(MCONTACT, HANDLE, const wchar_t*) override;
 int FileCancel(MCONTACT, HANDLE) override;
 int Authorize(MEVENT) override;
 int AuthDeny(MEVENT,const wchar_t*) override;
 int AuthRequest(MCONTACT,const wchar_t*) override;
 int GetInfo(MCONTACT,int) override;
 int SetStatus(int) override;
 // Called by a future status-menu controller; no menu is registered yet.
 bool SetExtendedStatus(const std::string& uri, const std::string& title,
                        const std::string& description);
 MWindow OnCreateAccMgrUI(MWindow) override;
 void OnModulesLoaded() override;
 void OnShutdown() override;
 int __cdecl OnOptionsInit(WPARAM,LPARAM);
};
struct CMPlugin : public ACCPROTOPLUGIN<CMrimProto> {
 CMPlugin();
 int Load() override;
};
