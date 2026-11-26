"""Compile extracted contact creation paths with strict mock SDKs (not real Miranda)."""
from pathlib import Path
import os, subprocess, tempfile
ROOT=Path(__file__).resolve().parent
MOCK=r'''
#include <cassert>
#include <cstring>
#include <string>
using MCONTACT=unsigned;
static int adds, binds, flag, writes, put;
static bool fail, existing;
static std::string bound;
#ifdef NEW_API
#define DBAC_NOTINLIST 1
MCONTACT db_add_contact(const char* module,int flags){assert(std::string(module)=="PMLMRIM_2");++adds;if(fail)return 0;bound=module;flag=flags;return 42;}
#else
MCONTACT db_add_contact(){++adds;return fail?0:42;}
void Proto_AddToContact(MCONTACT c,const char* module){assert(c==42);++binds;bound=module;}
void db_set_b(MCONTACT c,const char* module,const char* key,int value){assert(c==42&&std::string(module)=="CList"&&std::string(key)=="NotOnList");flag=value;}
#endif
void MrimContactDiag(const char*,unsigned=0){}
const char* Proto_GetBaseAccountName(MCONTACT c){assert(c==42);return bound.c_str();}
int mir_strcmp(const char*a,const char*b){return std::strcmp(a,b);}
namespace Contact{void PutOnList(MCONTACT c){assert(c==17);++put;}void Hide(MCONTACT c,bool b){assert(c==17&&!b);}}
void db_unset(MCONTACT c,const char*,const char*){assert(c==17);}
#define ID_STATUS_OFFLINE 40071
class CMrimProto{public:
 const char* m_szModuleName="PMLMRIM_2";
 MCONTACT FindContact(const char*){return existing?17:0;}
 MCONTACT EnsureContact(const char*);
 MCONTACT AuthContact();
 void setString(MCONTACT c,const char*,const char* v){assert(c==42&&std::string(v)=="user@example.org");++writes;}
 void setWord(MCONTACT c,const char*,int v){assert(c==42&&v==ID_STATUS_OFFLINE);++writes;}
};
static void reset(){adds=binds=flag=writes=put=0;fail=existing=false;bound.clear();}
'''
CASES=r'''
int main(){CMrimProto p;
 reset();assert(p.EnsureContact("user@example.org")==42&&adds==1&&flag==0&&writes==2&&bound=="PMLMRIM_2");
 reset();assert(p.AuthContact()==42&&adds==1&&flag==1&&writes==3&&bound=="PMLMRIM_2");
 reset();existing=true;assert(p.EnsureContact("user@example.org")==17&&!adds&&put==1);
 reset();existing=true;assert(p.AuthContact()==17&&!adds&&!writes);
 reset();fail=true;assert(!p.EnsureContact("user@example.org")&&adds==1&&!writes&&!binds);
 reset();fail=true;assert(!p.AuthContact()&&adds==1&&!writes&&!binds);
}
'''
with tempfile.TemporaryDirectory() as td:
 td=Path(td)
 for flavor in ('x64','windows-xp-x86'):
  d=ROOT/flavor/'0.96.7/protocols/PMLMRIM/src'
  p=(d/'proto.cpp').read_text(encoding='utf-8-sig'); s=(d/'server.cpp').read_text(encoding='utf-8-sig')
  ensure=p[p.index('MCONTACT CMrimProto::EnsureContact('):p.index('// Server indices are valid only')]
  start=s.index('    MCONTACT c=FindContact(m.sender.c_str());',s.index('// MRIM MESSAGE_FLAG_AUTHORIZE'))
  end=s.index('    if (c) {\n     setByte(c,"Grant"',start)
  auth='MCONTACT CMrimProto::AuthContact(){struct {std::string sender="user@example.org";} m;\n'+s[start:end]+'return c; }\n'
  for new in (False,True):
   cpp=td/'test.cpp'; exe=td/'test';cpp.write_text(MOCK+ensure+auth+CASES)
   args=[os.environ.get('CXX','g++'),'-std=c++17'];args+=['-DNEW_API'] if new else []
   subprocess.run(args+[str(cpp),'-o',str(exe)],check=True);subprocess.run([str(exe)],check=True)
   print(f'{flavor}/0.96.7: {"new" if new else "old"} API passed',flush=True)
