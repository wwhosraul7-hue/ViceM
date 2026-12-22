#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include "bonepreview.h"
using namespace bonepreview;
int main() {
    Scan rig{};
    rig.count = rig.slots = 12;
    rig.bones[2].slot = 3;
    rig.bones[2].parent = 1;
    Batch b{};
    b.count = 1;
    auto& e = b.rows[0];
    e.bone = 2;
    e.rotation[3] = 1;
    e.scale[0] = e.scale[1] = e.scale[2] = 1;
    assert(valid(rig,b));
    b.rows[1] = e;
    b.count = 2;
    assert(!valid(rig,b));
    b.count = 1;
    e.delta[0] = NAN; assert(!valid(rig,b));
    e.delta[0] = .11f;
    e.scale[2] = 4; assert(!valid(rig,b));
    e.scale[2] = 3.2f;
    e.rotation[3] = 0; assert(!valid(rig,b));
    e.rotation[1] = 1; assert(valid(rig,b));
    float pose[12] = {0,0,0,1,0,0,0,1,1,1,1,0}, saved[12];
    memcpy(saved,pose,sizeof pose);
    Change c{};
    assert(stage(c,pose,e));
    write(&c,1,false);
    assert(pose[1]==1 && pose[3]==0 && pose[4]==.11f && pose[10]==3.2f);
    write(&c,1,true);
    assert(!memcmp(saved,pose,sizeof pose));
    e.bone = 12; assert(!valid(rig,b));
    puts("bonepreview: limits, duplicate slots, rotation, translation, scale and restore passed");
}
