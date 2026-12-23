#include "rescue_window.h"
#include <cassert>
int main() {
    using in12::RescueWindow;
    using Action=RescueWindow::Action;
    RescueWindow window;
    const uint32_t start=0xffff0000u;
    assert(window.poll(start,false,false)==Action::none);
    assert(window.poll(start+30000,false,true)==Action::none);
    assert(window.poll(start+329999,false,true)==Action::none);
    assert(window.poll(start+330000,false,false)==Action::none);
    assert(window.poll(start+389999,false,false)==Action::none);
    assert(window.poll(start+390000,false,false)==Action::open);
    assert(window.poll(start+689999,false,false)==Action::none);
    assert(window.poll(start+690000,false,false)==Action::close);
    assert(window.poll(start+790000,false,false)==Action::none);
    assert(window.poll(10,true,false)==Action::none);
    assert(window.poll(11,false,false)==Action::none);
    assert(window.poll(60011,false,false)==Action::open);
    assert(window.poll(60012,true,false)==Action::close);
    assert(window.poll(60013,false,false)==Action::none);
    assert(window.poll(120013,false,false)==Action::open);
    assert(window.poll(120014,false,true)==Action::close);
}
