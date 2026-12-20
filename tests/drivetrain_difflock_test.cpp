#include "../src/drivetrain_difflock.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace drive::difflock;
// Fake 1.0.2.1 scratch buffers, as in drivetrain_wheelbrake_test.cpp.
template<int n> struct alignas(16) Obj {
    unsigned char bytes[n]{};
    uintptr_t addr() { return reinterpret_cast<uintptr_t>(this); }
    template<class T> void put(int i,T v) { assert(i+sizeof(T)<=n); memcpy(bytes+i,&v,sizeof(T)); }
    template<class T> T at(int i) const { T v; memcpy(&v,bytes+i,sizeof(T)); return v; }
};
struct Fixture {
    Obj<64> context; Obj<0x340> fixed; Obj<0x1400> body; Obj<0x12a0> info[4]; Obj<0x100> wheels[4];
    Request req{0x10000,0x20000,14,rear,100,100};
    Fixture(bool fwd=false, bool rwd=true) {
        context.put(8,fixed.addr()); context.put(16,body.addr());
        body.put(0x2a8,req.box); body.put(0x2a0,req.motor);
        fixed.put(0x64,4);
        for (int i=0;i<4;i++) {
            fixed.put(0x2e8+8*i,info[i].addr()); body.put(0x1270+8*i,wheels[i].addr());
            info[i].put(0x1188,wheels[i].addr()); info[i].put(0x1290,.34f);
            const bool driven = i<2 ? fwd : rwd;
            info[i].put<uint8_t>(0x1198,driven ? 0x10 : 0); wheels[i].put(8,1.f);
            wheels[i].put(0,1.3f); wheels[i].put(12,1.f+i); wheels[i].put(20,50.f+10*i);
        }
    }
    float omega(int i) const { return wheels[i].at<float>(20); }
    float drive(int i) const { return wheels[i].at<float>(12); }
    float momentum() const { float s=0; for(int i=0;i<4;i++) s+=1.3f*(omega(i)+drive(i)); return s; }
};
static bool near(float a,float b) { return std::abs(a-b)<1e-3f; }
int main() {
    // Rear lock on RWD: both rear wheels share speed and drive, fronts untouched, momentum kept.
    { Fixture f; const float m=f.momentum();
      assert(apply(f.context.addr(),f.req,110)==rear);
      assert(near(f.omega(2),75.f) && near(f.omega(3),75.f) && near(f.drive(2),3.5f) && near(f.drive(3),3.5f));
      assert(f.omega(0)==50.f && f.omega(1)==60.f && near(f.momentum(),m)); }
    // Partial strength moves halfway.
    { Fixture f; f.req.strength=50; apply(f.context.addr(),f.req,110);
      assert(near(f.omega(2),72.5f) && near(f.omega(3),77.5f)); }
    // Front lock on a RWD car does nothing (undriven axle).
    { Fixture f; f.req.bits=front; assert(apply(f.context.addr(),f.req,110)==0 && f.omega(0)==50.f); }
    // Centre lock on AWD: axle means meet, left/right split preserved.
    { Fixture f(true,true); f.req.bits=center; const float m=f.momentum();
      assert(apply(f.context.addr(),f.req,110)==center);
      assert(near(f.omega(0)+f.omega(1),f.omega(2)+f.omega(3)) && near(f.omega(1)-f.omega(0),10.f) && near(f.momentum(),m)); }
    // Full lock on AWD: all four equal.
    { Fixture f(true,true); f.req.bits=front|rear|center; assert(apply(f.context.addr(),f.req,110)==7);
      for(int i=1;i<4;i++) assert(near(f.omega(i),f.omega(0)) && near(f.drive(i),f.drive(0))); }
    // Centre lock on RWD is skipped.
    { Fixture f; f.req.bits=center; assert(apply(f.context.addr(),f.req,110)==0); }
    // Different radii: linear speeds equal, not angular.
    { Fixture f; f.info[3].put(0x1290,.5f); apply(f.context.addr(),f.req,110);
      assert(near(f.omega(2)*.34f,f.omega(3)*.5f)); }
    // ESC on a rear wheel keeps the rear group open; on a front wheel it doesn't.
    { Fixture f; assert(apply(f.context.addr(),f.req,110,4)==0 && f.omega(2)==70.f);
      assert(apply(f.context.addr(),f.req,110,1)==rear); }
    // Expiry, identity and layout checks.
    { Fixture f; assert(!apply(f.context.addr(),f.req,99) && !apply(f.context.addr(),f.req,186));
      f.req.motor++; assert(!apply(f.context.addr(),f.req,110)); f.req.motor--;
      f.fixed.put(0x64,2); assert(!apply(f.context.addr(),f.req,110)); f.fixed.put(0x64,4);
      f.info[2].put(0x1188,f.wheels[1].addr()); assert(!apply(f.context.addr(),f.req,110)); }
    for (int s : {0,101}) { Fixture f; f.req.strength=s; assert(!apply(f.context.addr(),f.req,110)); }
    for (int m=Off;m<=All;m++) { Request r{}; r.bits=bits(m); assert((r.bits!=0)==(m!=Off)); }
    // Mailbox.
    { Fixture f; Mailbox box; Request got; box.submit(f.req); assert(box.take(got) && got.bits==rear);
      box.cancel(); assert(!box.take(got)); f.req.bits=0; box.submit(f.req); assert(!box.take(got)); }
    puts("Diff lock: rear, partial, undriven, centre, full, radii, ESC priority, expiry, mailbox passed");
}
