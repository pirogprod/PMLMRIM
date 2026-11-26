#pragma once
// MRIM redirector (TCP/2042): ASCII line "hostname:port\n".
// Strict parsing: never treat port 2042 as an MRIM packet transport.
#include <string>
#include <cstdlib>
namespace pmlmrim {
inline bool ParseRedirectTarget(const std::string& reply, std::string& host, int& port) {
 host.clear(); port=0;
 if(reply.empty() || reply.size() > 255) return false;
 std::string line=reply;
 const size_t eol=line.find_first_of("\r\n");
 if(eol != std::string::npos) line.resize(eol);
 if(line.empty() || line.size() > 253) return false;
 const size_t colon=line.rfind(':');
 if(colon == std::string::npos || colon == 0 || colon == line.size()-1) return false;
 if(line.find(':') != colon) return false; // no ambiguous unbracketed IPv6
 std::string hostname=line.substr(0,colon);
 std::string digits=line.substr(colon+1);
 if(digits.empty() || digits.size()>5) return false;
 for(char c:hostname)
  if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='-')) return false;
 for(char c:digits) if(c<'0'||c>'9') return false;
 const int selected=atoi(digits.c_str());
 if(selected<1 || selected>65535 || selected==2042) return false;
 host=hostname;port=selected;return true;
}
}
