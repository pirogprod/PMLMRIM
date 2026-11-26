#include "stdafx.h"
#include <memory>
#include <algorithm>
#include <cctype>
#include <m_userinfo.h>
// One shared extra-icon slot for all PMLMRIM accounts.
static HANDLE g_mrimXIconSlot = nullptr;
static HANDLE g_mrimXImages[105] = {}; // Server identifiers status_0 through status_104
static std::vector<CMrimProto*> g_mrimXAccounts;
// Account destruction can overlap contact-list callbacks. Protect the raw
// pointers for the whole duration of callback dispatch on Win32.
#if defined(_M_IX86)
static mir_cs g_mrimXAccountsLock;
#endif

#if defined(_M_IX86)
// Keep all ExtraIcon API calls on the GUI thread. OnModulesLoaded is invoked
// on the Miranda UI thread; the network workers only PostMessage a contact ID.
// A message-only window exists on Windows XP SP3 (target: v141_xp).
static HWND g_mrimXDispatchWindow = nullptr;
static const UINT WM_MRIM_XSTATUS_REFRESH = WM_APP + 0x352;
static const wchar_t kMrimXDispatchClass[] = L"PMLMRIM_X86_XStatus_Dispatch_v1";
static LRESULT CALLBACK MrimXStatusWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
 if (msg == WM_MRIM_XSTATUS_REFRESH) {
  CMrimProto::ApplyXStatusIcons(wp, 0);
  return 0;
 }
 if (msg == WM_CLOSE) {
  DestroyWindow(hwnd);
  return 0;
 }
 if (msg == WM_DESTROY) {
  if (g_mrimXDispatchWindow == hwnd) g_mrimXDispatchWindow = nullptr;
  return 0;
 }
 return DefWindowProcW(hwnd, msg, wp, lp);
}
static void MrimCreateXStatusDispatcher()
{
 if (g_mrimXDispatchWindow) return;
 WNDCLASSW wc = {};
 wc.lpfnWndProc = MrimXStatusWndProc;
 wc.hInstance = g_plugin.getInst();
 wc.lpszClassName = kMrimXDispatchClass;
 // Class may already exist after profile/account reinitialization.
 if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
 g_mrimXDispatchWindow = CreateWindowExW(0, kMrimXDispatchClass, L"", 0,
  0, 0, 0, 0, HWND_MESSAGE, nullptr, g_plugin.getInst(), nullptr);
}
static void MrimPostXStatusRefresh(MCONTACT contact)
{
 HWND hwnd = g_mrimXDispatchWindow;
 if (hwnd && contact) PostMessageW(hwnd, WM_MRIM_XSTATUS_REFRESH,
  (WPARAM)contact, 0);
}
#endif


static int MrimXStatusResource(const char *uri);
bool MrimIsSupportedXStatus(const std::string& uri);

int __cdecl CMrimProto::RebuildXStatusIcons(WPARAM, LPARAM)
{
 for (int id=1; id<=104; ++id) {
  g_mrimXImages[id]=nullptr;
  char uri[32]; mir_snprintf(uri, "status_%d", id);
  if (!MrimIsSupportedXStatus(uri)) continue; // load icons only for catalogued statuses
  int resource=MrimXStatusResource(uri);
  if (resource == 33004) continue;
  HICON icon=(HICON)LoadImageW(g_plugin.getInst(),MAKEINTRESOURCEW(resource),IMAGE_ICON,16,16,LR_DEFAULTCOLOR);
  if (icon) { g_mrimXImages[id]=ExtraIcon_AddIcon(icon); DestroyIcon(icon); }
 }
 return 0;
}

void CMrimProto::ApplyXStatusIcon(MCONTACT hContact)
{
#if defined(_M_IX86)
 // Network/background calls are marshalled to the GUI message queue.
 // The dispatcher uses ApplyXStatusIcons, not this method, to avoid recursion.
 // Do not call GetWindowThreadProcessId with a missing/destroyed window.
 // While the dispatcher is unavailable, skip extra-icon UI work rather
 // than invoke the ExtraIcon API on a network thread.
 HWND dispatcher = g_mrimXDispatchWindow;
 if (!dispatcher || !IsWindow(dispatcher)) return;
 DWORD guiThread = GetWindowThreadProcessId(dispatcher, nullptr);
 if (!guiThread) return;
 if (GetCurrentThreadId() != guiThread) {
  MrimPostXStatusRefresh(hContact);
  return;
 }
#endif

 if (!g_mrimXIconSlot || !hContact) return;
 // Match PMLICQ: INVALID_HANDLE_VALUE means NO extra icon.
 // ExtraIcon_Clear is not used: explicit SetIcon removal avoids default slot images.
 const WORD status = getWord(hContact, "Status", ID_STATUS_OFFLINE);
 const BYTE active = getByte(hContact, "XStatusActive", 0);
 if (status == ID_STATUS_OFFLINE || !active) {
  ExtraIcon_SetIcon(g_mrimXIconSlot, hContact, INVALID_HANDLE_VALUE);
  debugLogA("MRIM XICON: cleared contact=%llu offline=%d active=%u",
   (unsigned long long)hContact, status == ID_STATUS_OFFLINE, (unsigned)active);
  return;
 }
 auto uri = getMStringA(hContact, "XStatusUri");
 if (uri.IsEmpty() || !MrimIsSupportedXStatus(uri.c_str())) {
  ExtraIcon_SetIcon(g_mrimXIconSlot, hContact, INVALID_HANDLE_VALUE);
  debugLogA("MRIM XICON: cleared contact=%llu unsupported-or-empty-uri",
   (unsigned long long)hContact);
  return;
 }
 const char *value = uri.c_str();
 int id = -1;
 if (!_strnicmp(value, "status_", 7)) {
  char *end = nullptr;
  long v = strtol(value + 7, &end, 10);
  if (end && *end == 0 && v >= 1 && v <= 104) id = (int)v;
 }
 // Generic fallback is intentionally forbidden: if this URI has no matching
 // icon resource, the contact gets NO extra icon, not an unrelated smiley.
 HANDLE image = id > 0 ? g_mrimXImages[id] : nullptr;
 if (!image || image == INVALID_HANDLE_VALUE) {
  ExtraIcon_SetIcon(g_mrimXIconSlot, hContact, INVALID_HANDLE_VALUE);
  debugLogA("MRIM XICON: cleared contact=%llu missing-image uri=%s",
   (unsigned long long)hContact, value);
  return;
 }
 // Show only the supported, active server-provided X-status icon.
 ExtraIcon_SetIcon(g_mrimXIconSlot, hContact, image);
 debugLogA("MRIM XICON: set contact=%llu uri=%s", (unsigned long long)hContact, value);
}

int __cdecl CMrimProto::ApplyXStatusIcons(WPARAM wParam, LPARAM)
{
 MCONTACT hContact=(MCONTACT)wParam;
 if (!hContact) return 0;
 const char* account=Proto_GetBaseAccountName(hContact);
 if (!account) return 0;
#if defined(_M_IX86)
 // Hold the lock while invoking the instance method: merely copying the
 // pointer under lock would still allow the destructor to free it before use.
 mir_cslock accountLock(g_mrimXAccountsLock);
#endif
 for (auto* proto:g_mrimXAccounts)
  if (proto && !mir_strcmp(account, proto->m_szModuleName)) { proto->ApplyXStatusIcon(hContact); break; }
 return 0;
}

CMrimProto::CMrimProto(const char* module,const wchar_t* user):PROTO<CMrimProto>(module,user),m_server(this,"Server",L"mrim.mail.ru"),m_port(this,"Port",2042),m_avatarServer(this,"AvatarServer",L"obraz.foto.mail.ru"),m_avatarPort(this,"AvatarPort",80){
 NETLIBUSER n={};n.flags=NUF_OUTGOING|NUF_UNICODE;n.szSettingsModule=m_szModuleName;n.szDescriptiveName.w=m_tszUserName;m_hNetlibUser=Netlib_RegisterUser(&n);
 HookProtoEvent(ME_OPT_INITIALISE,&CMrimProto::OnOptionsInit);
#if defined(_M_IX86)
 { mir_cslock accountLock(g_mrimXAccountsLock); g_mrimXAccounts.push_back(this); }
#else
 g_mrimXAccounts.push_back(this);
#endif
 CreateProtoService("/ChooseXStatus", &CMrimProto::OnChooseXStatus);
 CreateProtoService("/PublishMicroblog", &CMrimProto::OnPublishMicroblog);
 CreateProtoService("/ShowMicroblogs", &CMrimProto::OnShowMicroblogs);
 CreateProtoService(PS_GETAVATARCAPS, &CMrimProto::OnAvatarCaps);
 CreateProtoService(PS_GETAVATARINFO, &CMrimProto::OnGetAvatarInfo);
 HookProtoEvent(ME_CLIST_PREBUILDSTATUSMENU, &CMrimProto::OnPreBuildStatusMenu);
}
CMrimProto::~CMrimProto(){
#if defined(_M_IX86)
 // Remove first: any queued GUI refresh must not dereference this instance
 // during Shutdown or after it has been freed.
 { mir_cslock accountLock(g_mrimXAccountsLock);
   g_mrimXAccounts.erase(std::remove(g_mrimXAccounts.begin(),g_mrimXAccounts.end(),this),g_mrimXAccounts.end()); }
 Shutdown();
#else
 Shutdown();
 g_mrimXAccounts.erase(std::remove(g_mrimXAccounts.begin(),g_mrimXAccounts.end(),this),g_mrimXAccounts.end());
#endif
#if defined(_M_IX86)
 // Close the message-only window on its owning thread before the DLL unloads.
 bool lastAccount = false;
 { mir_cslock accountLock(g_mrimXAccountsLock); lastAccount = g_mrimXAccounts.empty(); }
 if(lastAccount && g_mrimXDispatchWindow) {
  HWND hwnd = g_mrimXDispatchWindow;
  if (GetCurrentThreadId() == GetWindowThreadProcessId(hwnd, nullptr))
   DestroyWindow(hwnd);
  else {
   DWORD_PTR ignored = 0;
   SendMessageTimeoutW(hwnd, WM_CLOSE, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000, &ignored);
  }
 }
#endif
}
void CMrimProto::OnModulesLoaded(){
 GCREGISTER reg={};reg.pszModule=m_szModuleName;reg.ptszDispName=m_tszUserName;reg.iMaxText=4096;Chat_Register(&reg);
 HookProtoEvent(ME_GC_EVENT,&CMrimProto::OnChatEvent);
 CreateProtoService("/RetryAuth",&CMrimProto::OnRetryAuth);
 CreateProtoService("/CreateChat",&CMrimProto::OnCreateChat);
 CreateProtoService("/JoinChat",&CMrimProto::OnJoinChat);
 HookProtoEvent(ME_CLIST_PREBUILDCONTACTMENU,&CMrimProto::OnPreBuildContactMenu);
 if(!m_hRetryAuthMenu){CMenuItem mi(&g_plugin);mi.flags=CMIF_UNICODE;mi.name.w=LPGENW("Request authorization again");CMStringA service(FORMAT,"%s/RetryAuth",m_szModuleName);mi.pszService=service.GetBuffer();m_hRetryAuthMenu=Menu_AddContactMenuItem(&mi);}
 if(!m_hCreateChatMenu){CMenuItem mi(&g_plugin);mi.flags=CMIF_UNICODE;mi.name.w=LPGENW("Create MRIM conference");CMStringA service(FORMAT,"%s/CreateChat",m_szModuleName);mi.pszService=service.GetBuffer();m_hCreateChatMenu=Menu_AddContactMenuItem(&mi);}
 if(!m_hJoinChatMenu){CMenuItem mi(&g_plugin);mi.flags=CMIF_UNICODE;mi.name.w=LPGENW("Join / refresh MRIM conference");CMStringA service(FORMAT,"%s/JoinChat",m_szModuleName);mi.pszService=service.GetBuffer();m_hJoinChatMenu=Menu_AddContactMenuItem(&mi);}

 setAllContactStatuses(ID_STATUS_OFFLINE);
 HookProtoEvent(ME_USERINFO_INITIALISE,&CMrimProto::OnUserInfoInit);
 EnsureXStatusMenu();
#if defined(_M_IX86)
 MrimCreateXStatusDispatcher();
#endif
 if (!g_mrimXIconSlot) {
  g_mrimXIconSlot=ExtraIcon_RegisterCallback("pmlmrim_xstatus", "MRIM X-status", nullptr, RebuildXStatusIcons, ApplyXStatusIcons);
  if (g_mrimXIconSlot) RebuildXStatusIcons(0,0);
 }
 // Repair contacts imported by older builds as temporary/hidden. Only touch
 // contacts belonging to this protocol, not the user's other accounts.
 for(auto& c:AccContacts()){
  if(getByte(c,"ChatRoom",0))continue;
  {
   if(getMStringA(c,"Email").IsEmpty()){
    CMStringA oldEmail=getMStringA(c,"e-mail");
    if(!oldEmail.IsEmpty())setString(c,"Email",oldEmail.c_str());
   }
   Contact::PutOnList(c);
   Contact::Hide(c,false);
   // Do not resurrect cached icons from the previous session.
   setByte(c, "XStatusActive", 0);
   ApplyXStatusIcon(c);
   db_unset(c,"CList","NotOnList");db_unset(c,"CList","Hidden");
  }
 }
}

// Canonical URI list extracted from the supplied Mra(2).dll pointer table.
// Deliberately no guessed title/icon associations: IDs, captions and resource
// numbers live in separate tables in that DLL. The original artificial
// status_1..status_104 range contained invalid / unrelated entries.
struct MrimXStatusChoice { const char* uri; const wchar_t* caption; };
static const MrimXStatusChoice kMrimXStatusChoices[] = {
 {"status_29", L"На своей волне"},
 {"status_30", L"Полный релакс"},
 {"status_32", L"Всё под контролем"},
 {"status_33", L"Улетаю мыслями"},
 {"status_34", L"Грустно"},
 {"status_35", L"Расстроен"},
 {"status_36", L"Удивлен"},
 {"status_37", L"Злой"},
 {"status_38", L"Творю хаос"},
 {"status_39", L"Жопа"},
 {"status_40", L"На позитиве"},
 {"status_41", L"В режиме невидимки"},
 {"status_42", L"Класс"},
 {"status_43", L"Все круто!"},
 {"status_44", L"Фига"},
 {"status_45", L"Отвали"},
 // BETA: Jimm 2010 MRIM catalog. Separate IDs, do not remap Agent icons.
 {"status_5", L"Дома"},
 {"status_18", L"На работе"},
 {"status_19", L"На встрече"},
 {"status_7", L"Где я?"},
 {"status_10", L"Гуляю"},
 {"status_47", L"Ракета"},
 {"status_22", L"Работаю"},
 {"status_26", L"Учусь"},
 {"status_24", L"Телефон"},
 {"status_27", L"В школе"},
 {"status_23", L"Сплю"},
 {"status_4", L"Болею"},
 {"status_9", L"Готовлю"},
 {"status_6", L"Ем"},
 {"status_21", L"Пью кофе"},
 {"status_20", L"Пиво"},
 {"status_17", L"Курю"},
 {"status_8", L"Туалет"},
 {"status_15", L"Утка"},
 {"status_16", L"Играю"},
 {"status_28", L"Вы ошиблись номером"},
 {"status_51", L"Белка"},
 {"status_52", L"Звезда"},
 {"status_46", L"Череп"},
 {"status_12", L"Я криветко!"},
 {"status_13", L"Потерялся"},
 {"status_11", L"Инопланетянин"},
 {"status_14", L"Влюблен"},
 {"status_48", L"Ктулху"},

};
// Only these advertised X-status IDs are supported by the current PMLMRIM menu.
// Do not expose unknown remote X-statuses in the contact list / Tipper.
bool MrimIsSupportedXStatus(const std::string& uri)
{
 for (const auto& choice : kMrimXStatusChoices)
  if (!_stricmp(choice.uri, uri.c_str())) return true;
 return false;
}

struct MrimStatusDialogState { const wchar_t* caption; std::wstring message; };
static INT_PTR CALLBACK MrimStatusMessageProc(HWND dlg, UINT message, WPARAM wp, LPARAM lp)
{
 if (message == WM_INITDIALOG) {
  auto* state = reinterpret_cast<MrimStatusDialogState*>(lp);
  SetWindowLongPtrW(dlg, GWLP_USERDATA, (LONG_PTR)state);
  SetWindowTextW(dlg, L"Текст X-статуса PMLMRIM");
  HWND label = CreateWindowExW(0, L"STATIC", state->caption,
    WS_CHILD | WS_VISIBLE, 10, 8, 258, 18, dlg, nullptr, g_plugin.getInst(), nullptr);
  HWND edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", state->message.c_str(),
    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
    10, 29, 258, 22, dlg, (HMENU)100, g_plugin.getInst(), nullptr);
  HWND ok = CreateWindowExW(0, L"BUTTON", L"Установить",
    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
    103, 60, 80, 23, dlg, (HMENU)IDOK, g_plugin.getInst(), nullptr);
  HWND cancel = CreateWindowExW(0, L"BUTTON", L"Отмена",
    WS_CHILD | WS_VISIBLE | WS_TABSTOP,
    188, 60, 80, 23, dlg, (HMENU)IDCANCEL, g_plugin.getInst(), nullptr);
  HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
  for (HWND ctl : {label, edit, ok, cancel}) SendMessageW(ctl, WM_SETFONT, (WPARAM)font, TRUE);
  SetFocus(edit);
  return FALSE;
 }
 if (message == WM_COMMAND) {
  if (LOWORD(wp) == IDOK) {
   auto* state = reinterpret_cast<MrimStatusDialogState*>(GetWindowLongPtrW(dlg, GWLP_USERDATA));
   if (state) {
    wchar_t buffer[513] = {};
    GetDlgItemTextW(dlg, 100, buffer, _countof(buffer));
    state->message = buffer;
   }
   EndDialog(dlg, IDOK);
   return TRUE;
  }
  if (LOWORD(wp) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
 }
 if (message == WM_CLOSE) { EndDialog(dlg, IDCANCEL); return TRUE; }
 return FALSE;
}
static bool MrimAskStatusMessage(HWND owner, const wchar_t* caption, std::wstring& text)
{
 // No dialog resource needed; valid on both x86 and x64.
 DLGTEMPLATE tmpl = {};
 tmpl.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
 tmpl.dwExtendedStyle = 0;
 tmpl.cdit = 0;
 tmpl.x = 0; tmpl.y = 0; tmpl.cx = 150; tmpl.cy = 50;
 // DLGTEMPLATE followed by menu=0, class=0, title=0.
 struct { DLGTEMPLATE dlg; WORD zero[3]; } data = {tmpl, {0,0,0}};
 MrimStatusDialogState state = {caption, text};
 const INT_PTR result = DialogBoxIndirectParamW(g_plugin.getInst(), &data.dlg, owner,
   MrimStatusMessageProc, (LPARAM)&state);
 if (result != IDOK) return false;
 text.swap(state.message);
 return true;
}

INT_PTR __cdecl CMrimProto::OnPublishMicroblog(WPARAM, LPARAM)
{
 HWND owner = GetForegroundWindow();
 if (!m_online) {
  MessageBoxW(owner, L"Сначала подключитесь к MRIM.", L"PMLMRIM", MB_ICONINFORMATION);
  return 0;
 }
 if (!m_chatEnabled) {
  MessageBoxW(owner, L"Для микроблога требуется MRIM 1.20. Включите в настройках аккаунта Conferences / microblog (MRIM 1.20), переподключитесь и повторите публикацию.", L"PMLMRIM", MB_ICONINFORMATION);
  return 0;
 }
 std::wstring text;
 if (!MrimAskStatusMessage(owner, L"Микроблог (до 160 символов):", text)) return 0;
 if (text.empty() || text.size() > 160) {
  MessageBoxW(owner, L"Длина сообщения: от 1 до 160 символов UTF-16.", L"PMLMRIM", MB_ICONWARNING);
  return 0;
 }
 try {
  const auto seq=++m_seq;
  if (!SendPacket(pmlmrim::makeMicroblogPost(seq, text)))
   MessageBoxW(owner, L"Не удалось отправить запись.", L"PMLMRIM", MB_ICONWARNING);
  else {
   debugLogA("MRIM microblog: CHANGE_USER_BLOG_STATUS sent seq=%u units=%u",seq,(unsigned)text.size());
   MessageBoxW(owner, L"Запрос публикации отправлен. Проверьте запись на другом клиенте.", L"PMLMRIM", MB_ICONINFORMATION);
  }
 } catch (...) {
  MessageBoxW(owner, L"Ошибка формирования микроблога.", L"PMLMRIM", MB_ICONWARNING);
 }
 return 0;
}

INT_PTR __cdecl CMrimProto::OnShowMicroblogs(WPARAM, LPARAM)
{
 std::vector<MicroblogEntry> entries;
 { mir_cslock lock(m_csBlog); entries=m_microblogEntries; }
 std::wstring feed;
 if (entries.empty()) feed=L"Пока нет полученных записей микроблога.";
 else for (auto it=entries.rbegin(); it!=entries.rend(); ++it) {
  const auto sender=ptrW(mir_utf8decodeW(it->sender.c_str()));
  feed+=sender ? sender.get() : L"(неизвестный контакт)";
  feed+=L": ";feed+=it->text;feed+=L"\r\n\r\n";
  if (feed.size()>15000) break;
 }
 MessageBoxW(GetForegroundWindow(),feed.c_str(),L"PMLMRIM — микроблог",MB_ICONINFORMATION);
 return 0;
}

void CMrimProto::EnsureXStatusMenu()
{
 if (m_hXStatusMenu) return;
 HGENMENU root = Menu_GetProtocolRoot(this);
 if (!root) return;
 CMenuItem item(&g_plugin);
 item.root = root;
 item.pszService = "/ChooseXStatus";
 m_xStatusMenuLabel = L"X-status: ";
 const CMStringA initialUri = getMStringA("XStatusRequestedUri");
 bool found = false;
 for (const auto& choice : kMrimXStatusChoices)
  if (!mir_strcmpi(initialUri, choice.uri)) { m_xStatusMenuLabel += choice.caption; found = true; break; }
 if (!found) m_xStatusMenuLabel += L"Нет";
 item.flags |= CMIF_UNICODE;
 item.name.w = const_cast<wchar_t*>(m_xStatusMenuLabel.c_str()); // Miranda 0.96.7 CMenuItem expects mutable pointer
 item.position = 200100;
 m_hXStatusMenu = Menu_AddProtoMenuItem(&item, m_szModuleName);
 CMenuItem blog(&g_plugin);
 blog.root = root;
 blog.pszService = "/PublishMicroblog";
 blog.flags |= CMIF_UNICODE;
 blog.name.w = const_cast<wchar_t*>(L"Микроблог: опубликовать...");
 blog.position = 200101;
 m_hMicroblogMenu = Menu_AddProtoMenuItem(&blog, m_szModuleName);
 CMenuItem feed(&g_plugin);
 feed.root=root;
 feed.pszService="/ShowMicroblogs";
 feed.flags |= CMIF_UNICODE;
 feed.name.w=const_cast<wchar_t*>(L"Микроблог: последние записи...");
 feed.position=200102;
 Menu_AddProtoMenuItem(&feed, m_szModuleName);
}
int __cdecl CMrimProto::OnPreBuildStatusMenu(WPARAM, LPARAM)
{
 EnsureXStatusMenu();
 if (m_hXStatusMenu) {
  std::wstring label = L"X-status: ";
  const CMStringA currentUri = getMStringA("XStatusRequestedUri");
  bool found = false;
  for (const auto& choice : kMrimXStatusChoices)
   if (!mir_strcmpi(currentUri, choice.uri)) { label += choice.caption; found = true; break; }
  if (!found) label += L"Нет";
  if (label != m_xStatusMenuLabel) {
   m_xStatusMenuLabel = label;
   Menu_ModifyItem(m_hXStatusMenu, m_xStatusMenuLabel.c_str());
  }
 }
 return 0;
}
// The menu index is deliberately independent of the server URI.
// Only load numeric resources explicitly present in the Agent archive.
// Unverified status IDs use a neutral icon rather than a guessed picture.
static int MrimXStatusResource(const char *uri)
{
 if (!mir_strcmpi(uri, "status_chat")) return 33001;
 if (!mir_strcmpi(uri, "status_dnd")) return 33002;
 if (!mir_strcmpi(uri, "status_dating")) return 33003;
 if (_strnicmp(uri, "status_", 7)) return 33004;
 char *end = nullptr;
 const long value = strtol(uri + 7, &end, 10);
 if (!end || *end) return 33004;
 // These are actual files named status_N.ico in Agent(1).zip.
 // Other numeric files N.ico have unrelated numbering and are NOT used.
 switch (value) {
 case 29: return 34029;
 case 30: return 34030;
 case 32: return 34032;
 case 33: return 34033;
 case 34: return 34034;
 case 35: return 34035;
 case 36: return 34036;
 case 37: return 34037;
 case 38: return 34038;
 case 39: return 34039; // Original Agent ass.gif (ЖОПА)
 case 40: return 34040;
 case 41: return 34041;
 case 42: return 34042;
 case 43: return 34043;
 case 44: return 34044;
 case 45: return 34045;
 case 5: return 35005; // Jimm beta
 case 18: return 35018; // Jimm beta
 case 19: return 35019; // Jimm beta
 case 7: return 35007; // Jimm beta
 case 10: return 35010; // Jimm beta
 case 47: return 35047; // Jimm beta
 case 22: return 35022; // Jimm beta
 case 26: return 35026; // Jimm beta
 case 24: return 35024; // Jimm beta
 case 27: return 35027; // Jimm beta
 case 23: return 35023; // Jimm beta
 case 4: return 35004; // Jimm beta
 case 9: return 35009; // Jimm beta
 case 6: return 35006; // Jimm beta
 case 21: return 35021; // Jimm beta
 case 20: return 35020; // Jimm beta
 case 17: return 35017; // Jimm beta
 case 8: return 35008; // Jimm beta
 case 15: return 35015; // Jimm beta
 case 16: return 35016; // Jimm beta
 case 28: return 35028; // Jimm beta
 case 51: return 35051; // Jimm beta
 case 52: return 35052; // Jimm beta
 case 46: return 35046; // Jimm beta
 case 12: return 35012; // Jimm beta
 case 13: return 35013; // Jimm beta
 case 11: return 35011; // Jimm beta
 case 14: return 35014; // Jimm beta
 case 48: return 35048; // Jimm beta
 case 49: return 34049;
 case 50: return 34050;
 default: return 33004;
 }
}

// Menu bitmaps are local to the popup and are destroyed when it closes.
// Windows menus treat a 32-bit item bitmap as premultiplied ARGB.
// Drawing old Agent ICO resources directly into a zeroed DIB can leave the
// alpha channel zero, making a perfectly valid icon almost invisible.
// Compose on the current menu background and make all pixels opaque instead.
static HBITMAP MrimXStatusBitmap(HICON icon)
{
 if (!icon) return nullptr;
 BITMAPINFO info = {};
 info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
 info.bmiHeader.biWidth = 16;
 info.bmiHeader.biHeight = -16;
 info.bmiHeader.biPlanes = 1;
 info.bmiHeader.biBitCount = 32;
 info.bmiHeader.biCompression = BI_RGB;
 void *pixels = nullptr;
 HDC screen = GetDC(nullptr);
 if (!screen) return nullptr;
 HBITMAP bmp = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
 if (bmp && pixels) {
  HDC canvas = CreateCompatibleDC(screen);
  if (canvas) {
   HGDIOBJ previous = SelectObject(canvas, bmp);
   RECT bounds = {0, 0, 16, 16};
   FillRect(canvas, &bounds, GetSysColorBrush(COLOR_MENU));
   DrawIconEx(canvas, 0, 0, icon, 16, 16, 0, nullptr, DI_NORMAL);
   SelectObject(canvas, previous);
   DeleteDC(canvas);
   // The image is now opaque (including menu-colored background); ensure
   // Windows does not discard it because of stale alpha in legacy ICOs.
   auto *argb = static_cast<unsigned char *>(pixels);
   for (int i = 0; i < 16 * 16; ++i) argb[i * 4 + 3] = 255;
  }
  else {
   DeleteObject(bmp);
   bmp = nullptr;
  }
 }
 ReleaseDC(nullptr, screen);
 return bmp;
}

INT_PTR __cdecl CMrimProto::OnChooseXStatus(WPARAM, LPARAM)
{
 HMENU menu = CreatePopupMenu();
 if (!menu) return 1;
 std::vector<HBITMAP> bitmaps;
 const CMStringA savedUri = getMStringA("XStatusRequestedUri");
 AppendMenuW(menu, MF_STRING | (savedUri.IsEmpty() ? MF_CHECKED : 0), 1, L"Без X-статуса");
 AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
 for (size_t i = 0; i < _countof(kMrimXStatusChoices); ++i) {
  const auto &choice = kMrimXStatusChoices[i];
  if (i == 16) AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); // Jimm beta catalog
  const UINT command = (UINT)(1000 + i);
  AppendMenuW(menu, MF_STRING | (!mir_strcmpi(savedUri, choice.uri) ? MF_CHECKED : 0), command, choice.caption);
  HICON icon = (HICON)LoadImageW(g_plugin.getInst(),
    MAKEINTRESOURCEW(MrimXStatusResource(choice.uri)), IMAGE_ICON,
    16, 16, LR_DEFAULTCOLOR);
  if (icon) {
   HBITMAP bmp = MrimXStatusBitmap(icon);
   DestroyIcon(icon);
   if (bmp) {
    MENUITEMINFOW item = {};
    item.cbSize = sizeof(item);
    item.fMask = MIIM_BITMAP;
    item.hbmpItem = bmp;
    if (SetMenuItemInfoW(menu, command, FALSE, &item))
     bitmaps.push_back(bmp);
    else DeleteObject(bmp);
   }
  }
 }
 POINT point = {}; GetCursorPos(&point);
 HWND owner = GetForegroundWindow();
 int selected = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
                               point.x, point.y, 0, owner, nullptr);
 DestroyMenu(menu);
 for (auto bmp : bitmaps) DeleteObject(bmp);

 if (!selected) return 0;
 if (!m_online) {
  MessageBoxW(owner, L"Для изменения X-статуса подключитесь к MRIM.", L"PMLMRIM", MB_ICONINFORMATION);
  return 0;
 }
 if (selected == 1) {
  if (!SetExtendedStatus("", "", ""))
   MessageBoxW(owner, L"Не удалось отправить X-статус.", L"PMLMRIM", MB_ICONWARNING);
 } else if (selected >= 1000 && selected < 1000 + (int)_countof(kMrimXStatusChoices)) {
  const auto &choice = kMrimXStatusChoices[selected-1000];
  std::wstring text;
  if (!mir_strcmpi(savedUri, choice.uri)) {
   auto oldText = getMStringA("XStatusRequestedMessage");
   auto wide = ptrW(mir_utf8decodeW(oldText.c_str()));
   if (wide) text = wide.get();
  }
  if (!MrimAskStatusMessage(owner, choice.caption, text)) return 0;
  auto title = ptrA(mir_utf8encodeW(choice.caption));
  auto description = ptrA(mir_utf8encodeW(text.c_str()));
  if (!SetExtendedStatus(choice.uri, title ? title.get() : choice.uri,
                         description ? description.get() : ""))
   MessageBoxW(owner, L"Не удалось отправить X-статус.", L"PMLMRIM", MB_ICONWARNING);
 }
 return 0;
}

void CMrimProto::OnShutdown(){Shutdown();}
void CMrimProto::Shutdown(){
 m_stop=true;
 StopFileTransfers();
 // An offline transition does not necessarily trigger USER_STATUS per buddy.
 // Clear this protocol's extra icons explicitly on disconnect.
 for (auto &c : AccContacts()) {
  if(getByte(c,"ChatRoom",0))continue;
  setByte(c, "XStatusActive", 0);
  ApplyXStatusIcon(c);
 }
 mir_cslock l(m_csSend);
 if(m_hConn){Netlib_CloseHandle(m_hConn);m_hConn=nullptr;}
}
uint32_t CMrimProto::ToMrimStatus(int s){if(s==ID_STATUS_INVISIBLE)return pmlmrim::INVISIBLE;if(s==ID_STATUS_AWAY||s==ID_STATUS_NA||s==ID_STATUS_DND)return pmlmrim::AWAY;return pmlmrim::ONLINE;}
int CMrimProto::ToMirandaStatus(uint32_t s){if(s==pmlmrim::ONLINE || s==4u)return ID_STATUS_ONLINE;if(s==pmlmrim::AWAY)return ID_STATUS_AWAY;if(s==pmlmrim::INVISIBLE)return ID_STATUS_INVISIBLE;return ID_STATUS_OFFLINE;}
INT_PTR CMrimProto::GetCaps(int t,MCONTACT){switch(t){case PFLAGNUM_1:return PF1_IM|PF1_FILE|PF1_AUTHREQ|PF1_BASICSEARCH|PF1_SEARCHBYEMAIL|PF1_ADDSEARCHRES|PF1_USERIDISEMAIL;case PFLAGNUM_2:return PF2_ONLINE|PF2_SHORTAWAY|PF2_LONGAWAY|PF2_INVISIBLE;case PFLAGNUM_3:return PF2_SHORTAWAY|PF2_LONGAWAY;case PFLAGNUM_4:return PF4_AVATARS;case PFLAG_UNIQUEIDTEXT:return (INT_PTR)TranslateT("Email");case PFLAG_MAXLENOFMESSAGE:return 4096;}return 0;}

// x86 diagnostics for contact creation. No email addresses or message bodies are logged.
static void MrimContactDiag(const char *step, unsigned value = 0)
{
#if defined(_M_IX86)
 char folder[MAX_PATH] = {};
 DWORD n = GetTempPathA(MAX_PATH, folder);
 if (!n || n >= MAX_PATH) return;
 std::string path(folder);
 path += "PMLMRIM-x86-CONTACT-TRACE.txt";
 FILE *f = nullptr;
 if (fopen_s(&f, path.c_str(), "a") != 0 || !f) return;
 fprintf(f, "tick=%lu tid=%lu %s value=%u\n",
  (unsigned long)GetTickCount(), (unsigned long)GetCurrentThreadId(), step, value);
 fclose(f);
#else
 (void)step; (void)value;
#endif
}

MCONTACT CMrimProto::FindContact(const char* email){for(auto& c:AccContacts())if(!getByte(c,"ChatRoom",0) && (!mir_strcmpi(getMStringA(c,"Email"),email) || !mir_strcmpi(getMStringA(c,"e-mail"),email)))return c;return 0;}
MCONTACT CMrimProto::EnsureContact(const char* email)
{
 MrimContactDiag("Ensure ENTER");
 MrimContactDiag("email length", email ? (unsigned)strlen(email) : 0u);
 MrimContactDiag("module length", m_szModuleName ? (unsigned)strlen(m_szModuleName) : 0u);
 // Never create a bogus contact when the roster parser supplies an empty address.
 if (!email || !*email || !m_szModuleName || !*m_szModuleName) {
  MrimContactDiag("Ensure INVALID INPUT");
  return 0;
 }
 MCONTACT c = FindContact(email);
 if (c) {
  MrimContactDiag("Ensure EXISTING", (unsigned)c);
  Contact::PutOnList(c);
  Contact::Hide(c,false);
  db_unset(c,"CList","NotOnList");
  db_unset(c,"CList","Hidden");
  return c;
 }
 MrimContactDiag("Ensure db_add_contact BEFORE");

#ifdef DBAC_NOTINLIST
 c=db_add_contact(m_szModuleName, 0);
#else
 c=db_add_contact();
#endif
 MrimContactDiag(c ? "Ensure db_add_contact OK" : "Ensure db_add_contact FAILED",(unsigned)c);
 if (!c) return 0;
#ifndef DBAC_NOTINLIST
 MrimContactDiag("Ensure Proto bind BEFORE");
 Proto_AddToContact(c,m_szModuleName);
#endif
 const char *bound = Proto_GetBaseAccountName(c);
 MrimContactDiag(bound && !mir_strcmp(bound,m_szModuleName) ? "Ensure Proto bind OK" : "Ensure Proto bind MISMATCH");
 setString(c,"Email",email);
 setWord(c,"Status",ID_STATUS_OFFLINE);
 MrimContactDiag("Ensure EXIT OK",(unsigned)c);
 return c;
}

// Server indices are valid only for the current roster/session. The durable
// queue stores addresses, never indices, so a reconnect cannot delete a wrong row.
static std::string RosterKey(std::string email){
 for(char& ch:email)if(ch>='A'&&ch<='Z')ch=char(ch-'A'+'a');
 return email;
}
std::string CMrimProto::DeleteQueueKey(){
 const std::string login=RosterKey(getMStringA("Email").c_str());
 if(login.empty()||login.find_first_of("\r\n")!=std::string::npos)return {};
 T2Utf host(m_server);const int port=m_port;
 const std::string key="PendingRosterDeletes/"+RosterKey(host.get())+":"+std::to_string(port)+"/"+login;
 if(key.size()>250)return {};
 return key;
}
std::set<std::string> CMrimProto::ReadDeleteQueue(const std::string& key){
 std::set<std::string> result;if(key.empty())return result;
 const std::string data=getMStringA(key.c_str()).c_str();
 size_t at=0;while(at<data.size()){
  const size_t end=data.find('\n',at);const auto email=data.substr(at,end==std::string::npos?end:end-at);
  if(!email.empty())result.insert(email);
  if(end==std::string::npos)break;at=end+1;
 }
 return result;
}
bool CMrimProto::WriteDeleteQueue(const std::string& key,const std::set<std::string>& queue){
 if(key.empty())return false;
 std::string data;for(const auto& email:queue){data+=email;data+='\n';}
 // Write even the empty queue so the return code also reports storage errors.
 return db_set_s(0,m_szModuleName,key.c_str(),data.c_str())==0;
}
void CMrimProto::ResetRosterTracking(const std::string& key){
 mir_cslock lock(m_csRoster);m_rosterQueueKey=key;m_rosterReady=false;
 m_serverRoster.clear();m_rosterAdds.clear();m_rosterDeletes.clear();m_deletedThisSession.clear();m_removedOnServer.clear();
}
// Called with m_csRoster held. Do not retry a rejected request on a timer:
// its ID may have changed. The next complete roster supplies fresh IDs.
void CMrimProto::SendQueuedDelete(const std::string& email){
 if(!m_rosterReady||m_stop||m_rosterQueueKey.empty())return;
 for(const auto& item:m_rosterDeletes)if(item.second==email)return;
 auto it=m_serverRoster.find(email);if(it==m_serverRoster.end())return;
 const uint32_t seq=++m_seq;
 try{
  const auto packet=pmlmrim::makeRemoveContact(seq,it->second,m_chatEnabled?20:15);
  m_rosterDeletes[seq]=email;
  if(SendPacket(packet)){debugLogA("MRIM DELETE sent seq=%u id=%u",seq,it->second.id);return;}
 }catch(const std::exception& e){debugLogA("MRIM DELETE cannot encode: %s",e.what());}
 m_rosterDeletes.erase(seq);debugLogA("MRIM DELETE send failed; queued for reconnect");
}
bool CMrimProto::OnContactDeleted(MCONTACT c,uint32_t flags){
 // Do not echo a server-originated deletion, and leave conference handling alone.
 if((flags&CDF_FROM_SERVER)||getByte(c,"ChatRoom",0))return true;
 auto address=getMStringA(c,"Email");if(address.IsEmpty())address=getMStringA(c,"e-mail");
 const auto email=RosterKey(address.c_str());
 if(email.empty()||email.find('@')==std::string::npos||email.find_first_of("\r\n")!=std::string::npos||pmlmrim::isChatAddress(email))return true;
 mir_cslock lock(m_csRoster);
 const auto key=DeleteQueueKey();if(key.empty()){debugLogA("MRIM DELETE: account identity unavailable");return false;}
 // The standard local delete (flags=0) must also remove permanent MRIM buddies.
 // Ignore automatic cleanup of temporary, non-roster contacts.
 if(!(flags&CDF_DEL_CONTACT)&&!Contact::OnList(c)&&m_serverRoster.count(email)==0)return true;
 if(m_deletedThisSession.count(email)||m_removedOnServer.count(email))return true;
 auto queue=ReadDeleteQueue(key);queue.insert(email);
 if(!WriteDeleteQueue(key,queue)){debugLogA("MRIM DELETE could not persist queue");return false;}
 if(key==m_rosterQueueKey)SendQueuedDelete(email);
 return true;
}
void CMrimProto::TrackRoster(const std::vector<pmlmrim::RosterContact>& contacts){
 mir_cslock lock(m_csRoster);
 m_serverRoster.clear();m_removedOnServer.clear();
 for(const auto& entry:contacts){
  const auto email=RosterKey(entry.email);
  if(entry.flags&pmlmrim::CONTACT_FLAG_REMOVED)m_removedOnServer.insert(email);
  else m_serverRoster[email]=entry;
 }
 // A live row wins over an older removed row for the same address.
 for(const auto& item:m_serverRoster)m_removedOnServer.erase(item.first);
 m_rosterReady=true;
 if(m_rosterQueueKey.empty())return;
 auto queue=ReadDeleteQueue(m_rosterQueueKey);auto updated=queue;
 for(const auto& email:queue){
  if(m_serverRoster.count(email)){SendQueuedDelete(email);continue;}
  bool outstanding=false;
  for(const auto& add:m_rosterAdds)if(add.second==email)outstanding=true;
  for(const auto& del:m_rosterDeletes)if(del.second==email)outstanding=true;
  if(!outstanding){updated.erase(email);m_deletedThisSession.insert(email);}
 }
 if(updated!=queue)WriteDeleteQueue(m_rosterQueueKey,updated);
}
bool CMrimProto::SuppressRosterContact(const std::string& address){
 mir_cslock lock(m_csRoster);const auto email=RosterKey(address);
 return m_removedOnServer.count(email)||m_deletedThisSession.count(email)||ReadDeleteQueue(m_rosterQueueKey).count(email);
}
void CMrimProto::HandleRosterAddAck(const pmlmrim::Packet& p){
 mir_cslock lock(m_csRoster);auto it=m_rosterAdds.find(p.sequence);if(it==m_rosterAdds.end())return;
 const auto ack=pmlmrim::parseContactAck(p);
 const auto email=it->second;m_rosterAdds.erase(it);
 if(ack.status==0&&ack.id>=20&&ack.id!=0xffffffffu){
  pmlmrim::RosterContact entry;entry.email=email;entry.nickname=email;entry.id=ack.id;
  m_serverRoster[email]=entry;m_removedOnServer.erase(email);
  if(ReadDeleteQueue(m_rosterQueueKey).count(email))SendQueuedDelete(email);
 }
 debugLogA("MRIM ADD ack seq=%u status=%u id=%u",p.sequence,ack.status,ack.id);
}
void CMrimProto::HandleRosterDeleteAck(const pmlmrim::Packet& p){
 mir_cslock lock(m_csRoster);auto it=m_rosterDeletes.find(p.sequence);if(it==m_rosterDeletes.end())return;
 const auto ack=pmlmrim::parseContactAck(p);const auto email=it->second;m_rosterDeletes.erase(it);
 if(ack.status==0){
  m_serverRoster.erase(email);m_deletedThisSession.insert(email);
  auto queue=ReadDeleteQueue(m_rosterQueueKey);queue.erase(email);WriteDeleteQueue(m_rosterQueueKey,queue);
 }else debugLogA("MRIM DELETE rejected; will retry using next roster");
 debugLogA("MRIM DELETE ack seq=%u status=%u",p.sequence,ack.status);
}
MCONTACT CMrimProto::AddToList(int flags,PROTOSEARCHRESULT* p){
 if(!p)return 0;CMStringA email;if(p->flags&PSR_UNICODE)email=mir_u2a(p->id.w);else email=p->id.a;if(email.IsEmpty())return 0;
 if(flags&PALF_TEMPORARY)return EnsureContact(email);
 const auto address=RosterKey(email.c_str());
 mir_cslock lock(m_csRoster);
 for(const auto& del:m_rosterDeletes)if(del.second==address){debugLogA("MRIM ADD: removal awaiting ACK; retry after reconnect or ACK");return 0;}
 const auto key=DeleteQueueKey();auto queue=ReadDeleteQueue(key);
 if(queue.erase(address)&&!WriteDeleteQueue(key,queue))return 0;
 m_deletedThisSession.erase(address);m_removedOnServer.erase(address);
 auto c=EnsureContact(email);if(c){Contact::PutOnList(c);Contact::Hide(c,false);
  if(m_online&&!m_stop){const auto seq=++m_seq;m_rosterAdds[seq]=address;
   if(!SendPacket(pmlmrim::makeAddContact(seq,email.c_str())))m_rosterAdds.erase(seq);
  }
 }return c;
}
bool CMrimProto::SendPacket(const pmlmrim::Bytes& data){mir_cslock l(m_csSend);if(!m_hConn)return false;size_t pos=0;while(pos<data.size()){int n=Netlib_Send(m_hConn,(const char*)data.data()+pos,(int)(data.size()-pos),0);if(n<=0)return false;pos+=n;}return true;}
int CMrimProto::SetStatus(int s){int old=m_iStatus;m_iDesiredStatus=s;if(s==ID_STATUS_OFFLINE){Shutdown();m_iStatus=ID_STATUS_OFFLINE;ProtoBroadcastAck(0,ACKTYPE_STATUS,ACKRESULT_SUCCESS,(HANDLE)old,m_iStatus);return 0;}
 if(m_online){m_iStatus=s;const CMStringA requestedUri = getMStringA("XStatusRequestedUri");
  if (!requestedUri.IsEmpty() && MrimIsSupportedXStatus(requestedUri.c_str())) {
   const auto title=getMStringA("XStatusRequestedTitle");
   const auto message=getMStringA("XStatusRequestedMessage");
   SetExtendedStatus(requestedUri.c_str(),title.c_str(),message.c_str());
  } else SendPacket(pmlmrim::makeStatus(++m_seq,ToMrimStatus(s),m_chatEnabled?20:15));
  ProtoBroadcastAck(0,ACKTYPE_STATUS,ACKRESULT_SUCCESS,(HANDLE)old,m_iStatus);return 0;}
 if(IsStatusConnecting(m_iStatus))return 0;
 if(getMStringA("Email").IsEmpty()||getMStringA("Password").IsEmpty()){ProtoBroadcastAck(0,ACKTYPE_LOGIN,ACKRESULT_FAILED,nullptr,LOGINERR_BADUSERID);return 0;}
 m_stop=false;m_iStatus=ID_STATUS_CONNECTING;ProtoBroadcastAck(0,ACKTYPE_STATUS,ACKRESULT_SUCCESS,(HANDLE)old,m_iStatus);ForkThread(&CMrimProto::ServerThread);return 0;}
// Extended status requires the 1.15 wire format. This method is intentionally
// not invoked from SetStatus: legacy servers still speak MRIM 1.13.
bool CMrimProto::SetExtendedStatus(const std::string& uri, const std::string& title,
                                    const std::string& description) {
 if (!m_online || m_stop) return false;
 if (!uri.empty() && !MrimIsSupportedXStatus(uri)) return false;
 try {
  pmlmrim_xstatus::State st;
  st.status=uri.empty() ? ToMrimStatus(m_iStatus) : 4u;
  st.uri=uri;
  // Agent and Renaissance peers announce X-status identifiers in lower case.
  std::transform(st.uri.begin(),st.uri.end(),st.uri.begin(),[](unsigned char c){return (char)std::tolower(c);});
  st.title=m_chatEnabled?pmlmrim::utf8ToMrimUnicode(title):pmlmrim::utf8ToMrimText(title);
  st.description=m_chatEnabled?pmlmrim::utf8ToMrimUnicode(description):pmlmrim::utf8ToMrimText(description);
  const auto raw=pmlmrim_xstatus::makeChangePacket(++m_seq,st,1,m_chatEnabled?20:15);
  debugLogA("MRIM XStatus: sending status=0x%X uri=%s titleBytes=%u features=0x%X packetBytes=%u", st.status, st.uri.c_str(), (unsigned)st.title.size(), st.features, (unsigned)raw.size());
  if (!SendPacket(raw)) return false;
  debugLogA("MRIM XStatus: CHANGE_STATUS sent; server acceptance is not acknowledged by this command");
  // Locally requested values; server acceptance must be verified from presence.
  setString("XStatusRequestedUri",uri.c_str());
  setString("XStatusRequestedTitle",title.c_str());
  setString("XStatusRequestedMessage",description.c_str());
  // Update the status-menu label immediately; some Miranda builds only
  // issue ME_CLIST_PREBUILDSTATUSMENU when the menu is opened again.
  OnPreBuildStatusMenu(0, 0);
  return true;
 } catch (...) { return false; }
}

// The auth dialog passes its database event, not a contact handle.
int CMrimProto::Authorize(MEVENT hEvent) {
 DB::EventInfo event(hEvent);
 if (!event || event.eventType != EVENTTYPE_AUTHREQUEST || !event.pBlob) return 1;
 DB::AUTH_BLOB blob(event.pBlob);
 MCONTACT c=blob.get_contact();
 if (!c || !m_online) return 1;
 CMStringA email=getMStringA(c,"Email");
 if (email.IsEmpty()) return 1;
 try {
  if (!SendPacket(pmlmrim::makeAuthorizationGrant(++m_seq,email.c_str()))) return 1;
  setByte(c,"Grant",0);
  Contact::PutOnList(c);
  Contact::Hide(c,false);
  db_unset(c,"CList","NotOnList");
  db_unset(c,"CList","Hidden");
  return 0;
 } catch (...) { return 1; }
}

// MRIM has an affirmative AUTHORIZE command but no matching denial command.
// Declining dismisses the local pending approval without authorizing the peer.
int CMrimProto::AuthDeny(MEVENT hEvent,const wchar_t*) {
 DB::EventInfo event(hEvent);
 if (!event || event.eventType != EVENTTYPE_AUTHREQUEST || !event.pBlob) return 1;
 DB::AUTH_BLOB blob(event.pBlob);
 MCONTACT c=blob.get_contact();
 if (!c) return 1;
 setByte(c,"Grant",0);
 return 0;
}

int CMrimProto::AuthRequest(MCONTACT c,const wchar_t* reason) {
 if (!c || !m_online) return 1;
 CMStringA email=getMStringA(c,"Email");
 if (email.IsEmpty()) return 1;
 auto utf8=ptrA(mir_utf8encodeW(reason ? reason : L""));
 try {
  if (!SendPacket(pmlmrim::makeAuthorizationRequest(++m_seq,email.c_str(),utf8 ? utf8.get() : ""))) return 1;
  setByte(c,"Auth",1);
  return 0;
 } catch (...) { return 1; }
}

int CMrimProto::SendMsg(MCONTACT c,MEVENT,const char* msg){int seq=(int)++m_seq;CMStringA to=getMStringA(c,"Email");if(!m_online||to.IsEmpty()){ProtoBroadcastAsync(c,ACKTYPE_MESSAGE,ACKRESULT_FAILED,(HANDLE)(INT_PTR)seq,(LPARAM)TranslateT("Not connected"));return seq;}
 try{
  auto packet=pmlmrim::makeTextMessage(seq,to.c_str(),msg?msg:"",getByte("MessageEncoding",1)!=0);
  {mir_cslock l(m_csPending);m_pendingMessages[(uint32_t)seq]=c;}
  if(!SendPacket(packet)){
   {mir_cslock l(m_csPending);m_pendingMessages.erase((uint32_t)seq);}
   ProtoBroadcastAsync(c,ACKTYPE_MESSAGE,ACKRESULT_FAILED,(HANDLE)(INT_PTR)seq,(LPARAM)TranslateT("Network send failed"));
  }else debugLogA("MRIM message %d sent; waiting for server MESSAGE_STATUS",seq);
 }catch(...){
  {mir_cslock l(m_csPending);m_pendingMessages.erase((uint32_t)seq);}
  ProtoBroadcastAsync(c,ACKTYPE_MESSAGE,ACKRESULT_FAILED,(HANDLE)(INT_PTR)seq,(LPARAM)TranslateT("Message encoding failed"));
 }return seq;}

// Exact e-mail search. The result is reported ONLY after MRIM_CS_ANKETA_INFO
// confirms existence; do not manufacture a result locally.
// The Miranda Find/Add dialog calls PS_SEARCHBYEMAIL for the "E-mail address"
// radio button, not PS_BASICSEARCH. Both fields use the same MRIM exact
// address lookup, so keep one implementation for validation, pending requests
// and response ACKs.
HANDLE CMrimProto::SearchByEmail(const wchar_t* email)
{
 return SearchBasic(email);
}

HANDLE CMrimProto::SearchBasic(const wchar_t* id)
{
 if (!m_online || m_stop || !id || !*id) return nullptr;
 std::wstring email(id);
 // MRIM WP_REQUEST uses Username + Domain, not arbitrary text search.
 if (email.find_first_of(L" \t\r\n") != std::wstring::npos) return nullptr;
 const size_t at = email.find(L'@');
 if (at == std::wstring::npos || at == 0 || at + 1 >= email.size()) return nullptr;
 auto utf8 = ptrA(mir_utf8encodeW(email.c_str()));
 if (!utf8 || !*utf8) return nullptr;
 const uint32_t seq = ++m_seq;
 HANDLE handle = (HANDLE)(INT_PTR)seq;
 try {
  auto packet = pmlmrim::makeProfileRequest(seq, utf8.get());
  { mir_cslock lock(m_csPending);
    m_pendingSearches.emplace(seq, PendingSearch{handle,email,GetTickCount()}); }
  if (!SendPacket(packet)) {
   { mir_cslock lock(m_csPending); m_pendingSearches.erase(seq); }
   debugLogA("MRIM SEARCH: failed to send WP_REQUEST seq=%u",seq);
   return nullptr;
  }
  debugLogA("MRIM SEARCH: WP_REQUEST sent seq=%u",seq);
  return handle;
 }
 catch (const std::exception& e) {
  { mir_cslock lock(m_csPending); m_pendingSearches.erase(seq); }
  debugLogA("MRIM SEARCH: request error: %s",e.what());
  return nullptr;
 }
}

// Display the identity already known from the roster. The MRIM server's
// extended profile lookup is not implemented here; never invent personal data.
int CMrimProto::GetInfo(MCONTACT c,int){
 if(!c)return 1;
 CMStringA email=getMStringA(c,"Email");
 if(email.IsEmpty())return 1;
 setString(c,"e-mail",email.c_str());
 if(m_online){
  const uint32_t seq=++m_seq;
  {mir_cslock lock(m_csPending);m_pendingProfiles[seq]=c;}
  try { if(!SendPacket(pmlmrim::makeProfileRequest(seq,email.c_str()))){mir_cslock lock(m_csPending);m_pendingProfiles.erase(seq);} }
  catch(...) {mir_cslock lock(m_csPending);m_pendingProfiles.erase(seq);}
 }
 if(getMStringW(c,"Nick").IsEmpty()){
  auto at=strchr(email.c_str(),'@');
  std::string nick(email.c_str(),at?size_t(at-email.c_str()):strlen(email.c_str()));
  setWString(c,"Nick",ptrW(mir_utf8decodeW(nick.c_str())));
 }
 ProtoBroadcastAsync(c,ACKTYPE_GETINFO,ACKRESULT_SUCCESS,(HANDLE)1,0);
 return 0;
}


// Separate Miranda user-info page. The stock notes-only window has no MRIM
// fields unless a protocol registers its own CUserInfoPageDlg.
class CMrimInfoPage : public CUserInfoPageDlg {
 CMrimProto* m_proto;
public:
 CMrimInfoPage(CMrimProto* proto):CUserInfoPageDlg(g_plugin,IDD_MRIM_INFO),m_proto(proto) {}
 bool IsEmpty() const override { return false; }
 bool OnRefresh() override {
  if(!m_hContact || m_hContact==INVALID_CONTACT_ID)return true;
  const char* keys[]={"Email","Nick","FirstName","LastName","Gender","Age","BirthDate","City","Country","Phone","Location"};
  const wchar_t* titles[]={L"Email",L"Nickname",L"First name",L"Last name",L"Gender",L"Age",L"Birthday",L"City",L"Country",L"Phone",L"Location"};
  std::wstring output;
  for(size_t k=0;k<sizeof(keys)/sizeof(keys[0]);++k){
   DBVARIANT v={};
   if(db_get_ws(m_hContact,Proto_GetBaseAccountName(m_hContact),keys[k],&v)==0){
    if(v.pwszVal && *v.pwszVal){
     output+=titles[k];output+=L": ";
     // Translate only the MRIM gender codes for the profile display.
     if(k==4 && wcscmp(v.pwszVal,L"1.0")==0)output+=L"Мужской";
     else if(k==4 && wcscmp(v.pwszVal,L"2.0")==0)output+=L"Женский";
     else output+=v.pwszVal;
     output+=L"\r\n";
    }
    db_free(&v);
   } else if(k==0){
    if(db_get_s(m_hContact,Proto_GetBaseAccountName(m_hContact),"Email",&v)==0){
     if(v.pszVal){output+=L"Email: ";output+=ptrW(mir_utf8decodeW(v.pszVal));output+=L"\r\n";}db_free(&v);
    }
   }
  }
  if(output.empty())output=L"Profile not loaded. Press Refresh while online.";
  SetDlgItemTextW(GetHwnd(),IDC_PROFILE_TEXT,output.c_str());
  // IMPORTANT: OnRefresh is invoked by the modal user-info UI.
  // Do not perform network I/O or initiate repeated profile requests here.
  return true;
 }
};
int CMrimProto::OnUserInfoInit(WPARAM w,LPARAM l){
 MCONTACT c=(MCONTACT)l;
 if(c && mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName)==0){
  USERINFOPAGE page={};page.szTitle.w=LPGENW("MRIM profile");
  page.pDialog=new CMrimInfoPage(this);
  g_plugin.addUserInfo(w,&page);
  // Queue the profile fetch off the UI thread. The page reads cached DB fields.
  if(m_online) ForkThread(&CMrimProto::ProfileRequestThread, new MCONTACT(c));
 }
 return 0;
}

void __cdecl CMrimProto::ProfileRequestThread(void* arg){
 std::unique_ptr<MCONTACT> contact(static_cast<MCONTACT*>(arg));
 if(m_stop || !m_online || !*contact)return;
 GetInfo(*contact,0);
}


// Chat contacts are owned by Miranda's chat subsystem, not by the buddy importer.
static void MrimChatEvent(SESSION_INFO* si,int type,const std::string& actor,const std::string& text,const std::string& own,bool log=true)
{
 if(!si)return;
 auto uid=ptrW(mir_utf8decodeW(actor.c_str()));
 auto message=ptrW(mir_utf8decodeW(text.c_str()));
 GCEVENT e={};e.si=si;e.iType=type;e.pszUID.w=uid.get();e.pszNick.w=uid.get();e.pszText.w=message.get();
 e.pszStatus.w=TranslateT("Members");e.bIsMe=!actor.empty()&&!mir_strcmpi(actor.c_str(),own.c_str());
 e.dwFlags=log?GCEF_ADDTOLOG:GCEF_SILENT;e.time=(uint32_t)time(nullptr);Chat_Event(&e);
}
SESSION_INFO* CMrimProto::EnsureChat(const std::string& room,const std::string& title,bool request)
{
 if(!m_chatEnabled||!pmlmrim::isChatAddress(room))return nullptr;
 auto id=ptrW(mir_utf8decodeW(room.c_str()));
 auto name=ptrW(mir_utf8decodeW((title.empty()?room:title).c_str()));
 auto si=Chat_Find(id.get(),m_szModuleName);
 bool refresh=!si || si->wStatus==ID_STATUS_OFFLINE;
 if(!si){si=Chat_NewSession(GCW_CHATROOM,m_szModuleName,id.get(),name.get());if(!si)return nullptr;Chat_AddGroup(si,TranslateT("Members"));Chat_Control(si,SESSION_INITDONE);}
 else if(!title.empty())Chat_ChangeSessionName(si,name.get());
 Chat_Control(si,SESSION_ONLINE);
 if(refresh && request)SendPacket(pmlmrim::makeChatMembersRequest(++m_seq,room));
 return si;
}
void CMrimProto::HandleChat(const pmlmrim::IncomingMessage& m)
{
 const auto& c=m.chat;auto si=EnsureChat(m.sender,c.name, !m.hasChat || (c.type!=pmlmrim::MC_MEMBERS && c.type!=pmlmrim::MC_INVITE && c.type!=pmlmrim::MC_DESTROYED && c.type!=pmlmrim::MC_DETACHED));if(!si)return;
 const std::string own=getMStringA("Email").c_str();
 auto member=[&](const std::string& who,bool add,bool log){if(who.empty())return;auto uid=ptrW(mir_utf8decodeW(who.c_str()));bool exists=false;{mir_cslock l(si->csLock);for(auto &u:si->getUserList())if(!mir_wstrcmpi(u->pszUID,uid.get())){exists=true;break;}}if(add!=exists)MrimChatEvent(si,add?GC_EVENT_JOIN:GC_EVENT_PART,who,"",own,log);};
 if(!m.hasChat){if(!m.text.empty())MrimChatEvent(si,GC_EVENT_MESSAGE,m.sender,m.text,own);return;}
 switch(c.type){
 case pmlmrim::MC_MESSAGE:
  if(!c.actor.empty()&&!m.text.empty()&&mir_strcmpi(c.actor.c_str(),own.c_str())){member(c.actor,true,false);MrimChatEvent(si,GC_EVENT_MESSAGE,c.actor,m.text,own);}break;
 case pmlmrim::MC_MEMBERS:{
  std::vector<std::string> old;{mir_cslock l(si->csLock);for(auto &u:si->getUserList())old.push_back(T2Utf(u->pszUID).get());}
  for(const auto& who:old){bool found=false;for(const auto& now:c.members)if(!mir_strcmpi(who.c_str(),now.c_str())){found=true;break;}if(!found)member(who,false,false);}
  for(const auto& who:c.members)member(who,true,false);break;}
 case pmlmrim::MC_ADD_MEMBERS:for(const auto& who:c.members)member(who,true,true);break;
 case pmlmrim::MC_ATTACHED:member(c.actor,true,true);break;
 case pmlmrim::MC_DETACHED:member(c.actor,false,true);if(!mir_strcmpi(c.actor.c_str(),own.c_str()))Chat_Control(si,SESSION_OFFLINE);break;
 case pmlmrim::MC_DESTROYED:Chat_Control(si,SESSION_OFFLINE);break;
 case pmlmrim::MC_INVITE:member(c.actor,true,false);Chat_Control(si,SESSION_OFFLINE);Chat_SetStatusbarText(si,TranslateT("Invitation received. Use Join / refresh MRIM conference in the contact menu."));Chat_Control(si,WINDOW_VISIBLE);break;
 default:break;
 }
}
int __cdecl CMrimProto::OnChatEvent(WPARAM,LPARAM lp)
{
 auto e=(GCHOOK*)lp;if(!e||!e->si||mir_strcmp(e->si->pszModule,m_szModuleName)||!m_chatEnabled||!m_online)return 0;
 const std::string room=T2Utf(e->si->ptszID).get();if(!pmlmrim::isChatAddress(room))return 0;
 if(e->iType==GC_USER_MESSAGE && e->si->wStatus!=ID_STATUS_OFFLINE && e->ptszText && *e->ptszText){
  try{const std::string text=T2Utf(e->ptszText).get();auto packet=pmlmrim::makeTextMessage(++m_seq,room,text,getByte("MessageEncoding",1)!=0);packet[4]=20;
   if(SendPacket(packet)){const std::string own=getMStringA("Email").c_str();MrimChatEvent(e->si,GC_EVENT_MESSAGE,own,text,own);}
   else Chat_SetStatusbarText(e->si,TranslateT("Network send failed"));
  }catch(...){Chat_SetStatusbarText(e->si,TranslateT("Message encoding failed"));}
 }
 return 0;
}
int __cdecl CMrimProto::OnPreBuildContactMenu(WPARAM w,LPARAM)
{
 MCONTACT c=(MCONTACT)w;bool buddy=c&&!mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName)&&!getByte(c,"ChatRoom",0)&&!pmlmrim::isChatAddress(getMStringA(c,"Email").c_str());
 if(m_hRetryAuthMenu)Menu_ShowItem(m_hRetryAuthMenu,buddy&&m_online&&getByte(c,"Auth",0));
 if(m_hCreateChatMenu)Menu_ShowItem(m_hCreateChatMenu,buddy&&m_online&&m_chatEnabled);
 if(m_hJoinChatMenu)Menu_ShowItem(m_hJoinChatMenu,c&&m_online&&m_chatEnabled&&!mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName)&&getByte(c,"ChatRoom",0));
 return 0;
}
INT_PTR __cdecl CMrimProto::OnRetryAuth(WPARAM w,LPARAM)
{
 MCONTACT c=(MCONTACT)w;if(!c||mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName)||getByte(c,"ChatRoom",0)||!getByte(c,"Auth",0))return 1;
 return AuthRequest(c,TranslateT("Please authorize me"));
}
INT_PTR __cdecl CMrimProto::OnCreateChat(WPARAM w,LPARAM)
{
 MCONTACT c=(MCONTACT)w;if(!c||!m_chatEnabled||!m_online||mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName)||getByte(c,"ChatRoom",0))return 1;
 const std::string peer=getMStringA(c,"Email").c_str();if(peer.empty()||pmlmrim::isChatAddress(peer))return 1;
 const std::string title=std::string("Conference: ")+peer;const uint32_t seq=++m_seq;
 try{auto packet=pmlmrim::makeChatAttach(seq,"",title,{peer});{mir_cslock l(m_csPending);m_chatCreates[seq]=title;}if(SendPacket(packet))return 0;}catch(...){}
 {mir_cslock l(m_csPending);m_chatCreates.erase(seq);}return 1;
}

INT_PTR __cdecl CMrimProto::OnJoinChat(WPARAM w,LPARAM)
{
 MCONTACT c=(MCONTACT)w;if(!c||!m_chatEnabled||!m_online||mir_strcmp(Proto_GetBaseAccountName(c),m_szModuleName)||!getByte(c,"ChatRoom",0))return 1;
 auto si=Chat_Find(c,m_szModuleName);if(!si)return 1;const std::string room=T2Utf(si->ptszID).get();if(!pmlmrim::isChatAddress(room))return 1;
 const uint32_t seq=++m_seq;
 try{if(si->wStatus!=ID_STATUS_OFFLINE)return SendPacket(pmlmrim::makeChatMembersRequest(seq,room))?0:1;
  auto packet=pmlmrim::makeChatAttach(seq,room,T2Utf(si->ptszName).get());{mir_cslock l(m_csPending);m_chatJoins[seq]=room;}if(SendPacket(packet))return 0;
 }catch(...){} {mir_cslock l(m_csPending);m_chatJoins.erase(seq);}return 1;
}
