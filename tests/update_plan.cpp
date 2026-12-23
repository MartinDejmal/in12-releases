#include "update_plan.h"
#include <cassert>
#include <initializer_list>
#include <cstring>
using namespace in12;

int main() {
    const char* legacy="0fd3e2eb24ff50f9ab94d9d61802823ef9aff06920af9273992b4db982358415";
    const char* lab="bc0550074bf95851e54d1fcaef4b2331906402f1294ea5ad32b82dbfa0963a96";
    auto cap=imageCapacity(0x400000,0x400000,0x300000,450000,2600000,true);
    assert(cap==labImageLimit);
    assert(!imageCapacity(0x200000,0x400000,0x300000,450000,2600000,true));
    assert(!imageCapacity(0x400000,0x400000,0x100000,450000,2600000,true));
    assert(!imageCapacity(0x400000,0x400000,0x300000,450000,2600000,false));
    assert(!imageCapacity(0x400000,0x400000,0x300000,0,2600000,true));
    assert(imageCapacity(0x400000,0x400000,0x300000,400000,495920,true)==121u*4096);
    assert(imageCapacity(0x400000,0x400000,0x300000,400000,122u*4096-1,true)<legacySv12Size);
    assert(imageCapacity(0x400000,0x400000,0x300000,400000,122u*4096,true)>=legacySv12Size);
    UpdatePlan p;
    const auto compact=protectStorage(cap,true);
    assert(compact==0x7b000 && protectStorage(cap,false)==cap && protectStorage(0,true)==0);
    assert(planUpdate("lab","503808",lab,"1",compact,p));
    assert(!planUpdate("lab","503824",lab,"1",compact,p));
    assert(planUpdate("sv12","495920",legacy,"1",compact,p));
    // The rescue HTTP route must not be usable for general firmware uploads.
    assert(!planUpdate("lab","390656",lab,"1",cap,p,true));
    assert(!planUpdate("sv12","495920",lab,"1",cap,p,true));
    assert(!planUpdate("sv12","495920",legacy,"0",cap,p,true));
    assert(!planUpdate("sv12","495920",legacy,"1",491520,p,true));
    assert(planUpdate("sv12","495920",legacy,"1",cap,p,true));
    assert(p.matches(LocalImageKind::legacy12Candidate,495920,legacySv12Sha256));
    assert(planUpdate("sv12","495920",legacy,"1",cap,p));
    assert(p.matches(LocalImageKind::legacy12Candidate,495920,legacySv12Sha256));
    assert(!p.matches(LocalImageKind::lab20,495920,legacySv12Sha256));
    assert(!planUpdate("lab","495920",legacy,"1",cap,p));
    assert(!planUpdate("sv12","495920",lab,"1",cap,p));
    assert(!planUpdate("sv12","495920",legacy,"1",491520,p));
    assert(!planUpdate("sv12","495904",legacy,"1",cap,p));
    assert(!planUpdate("lab","390656",lab,"0",cap,p));
    assert(!planUpdate("fs","390656",lab,"1",cap,p));
    assert(!planUpdate("lab","390656","abc","1",cap,p));
    for (auto size : {"0","-1","1","8193","0123456","1044480","4295357952","398400 "})
        assert(!planUpdate("lab",size,lab,"1",cap,p));
    assert(p.target==LocalImageKind::legacy12Candidate);
    assert(planUpdate("lab","390656",lab,"1",cap,p));
    assert(!p.matches(LocalImageKind::unknown,p.size,p.digest));
    assert(!p.matches(LocalImageKind::lab20,p.size-1,p.digest));
    assert(!p.matches(LocalImageKind::lab20,p.size,legacySv12Sha256));
    assert(p.matches(LocalImageKind::lab20,p.size,p.digest));
}
