#include "wire.h"
#include <cassert>
using namespace wire;

int main() {
    Item welcome;
    welcome.kind = ITEM_PLAYER_BASELINE;
    welcome.net = 42;
    welcome.t = 0xfffffff0u;
    welcome.baseline.pos[0] = 42.5f;
    welcome.baseline.heading = 359.0f;
    Writer w(REL);
    w.item(welcome);
    assert(itemWireSize(welcome) == 44 && w.b.size() == 47);
    Reader r{w.b.data() + 3, w.b.size() - 3};
    Item read = r.item();
    assert(r.ok && r.n == 0 && read.net == welcome.net && read.t == welcome.t);
    assert(read.baseline.pos[0] == 42.5f && read.baseline.heading == 359.0f);
    assert(tdiff(1, welcome.t) > 0 && tdiff(welcome.t - 1, welcome.t) < 0);
    Reader shortRead{w.b.data() + 3, w.b.size() - 4};
    shortRead.item();
    assert(!shortRead.ok);

    // Independent of gameplay: retransmitting one missing bulk item releases later action(s) once.
    RelRecv recv;
    Item chat; chat.kind = ITEM_BLOB;
    Item action; action.kind = ITEM_EVENT; action.event = EVENT_JUMP;
    assert(recv.onRel(2, action, 15).empty());
    assert(recv.onRel(2, action, 50).empty());
    auto ready = recv.onRel(1, chat, 135);
    assert(ready.size() == 2 && ready[0].kind == ITEM_BLOB && ready[1].kind == ITEM_EVENT);
    assert(recv.stalls == 1 && recv.stallMsMax == 120);
    assert(recv.onRel(2, action, 140).empty());
}
