#include "handheld.h"
#include <cassert>
int main() {
    using namespace handheld;
    for (int i = -256; i < 512; ++i)
        assert(known(i) == ((i == 0 || i == 4 || i == 5 || i == 9 || i == 13 || i == 14) ? i : away));
    for (int i = 0; i < 256; ++i)
        assert(fromFlag(static_cast<uint8_t>(i)) == known(i - 1));

    Copy c;
    assert(!c.due(0));
    c.desire(9);
    assert(c.due(0) && c.decide(0, away, false) == Action::Make);
    c.submitted(Action::Make, away);
    assert(!c.due(1)); // engine can still report away just after make
    assert(c.decide(1000, 9, true) == Action::None && c.confirmed);
    c.desire(13);
    assert(c.due(1001) && c.decide(1001, 9, true) == Action::Change);
    c.submitted(Action::Change, 9);
    c.desire(14);
    assert(c.decide(1010, 13, true) == Action::Change);
    c.submitted(Action::Change, 13);
    c.desire(away);
    assert(c.decide(1020, 14, true) == Action::Drop);
    c.submitted(Action::Drop, 14);
    assert(!c.due(9000));

    Copy late;
    late.desire(5);
    assert(late.decide(1, away, false) == Action::None);
    late.desire(4);
    for (unsigned i = 0; i < 4; ++i) {
        assert(late.decide(late.next, away, false) == Action::Make);
        late.submitted(Action::Make, away);
    }
    assert(late.decide(late.next, away, false) == Action::None);
    late.desire(away);
    assert(late.decide(9000, away, true) == Action::Drop); // pending create, but model is ours

    Copy external;
    external.desire(9);
    assert(external.decide(1000, 9, true) == Action::None && !external.ours && external.contested);
    external.desire(13);
    assert(!external.due(2000)); // do not take it over even after it disappears
    external.desire(away);
    external.desire(9);
    assert(external.decide(3000, away, false) == Action::Make);
    external.submitted(Action::Make, away);
    assert(external.decide(4000, 9, true) == Action::None);
    external.desire(13);
    assert(external.decide(5000, 9, false) == Action::None && !external.ours); // different model
    external.desire(away);
    assert(external.decide(5100, 9, false) == Action::None);

    Copy replaced;
    replaced.desire(9);
    assert(replaced.decide(1000, away, false) == Action::Make);
    replaced.submitted(Action::Make, away);
    assert(replaced.decide(2000, 9, true) == Action::None);
    replaced.desire(away);
    assert(replaced.decide(3000, 4, true) == Action::None && !replaced.ours); // same model, unexpected state
}
