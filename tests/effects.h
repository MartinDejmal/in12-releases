// Included from display.cpp to exercise the same GPIO edge decoder.
static void slotCheck(DisplayScan& scan, Chain& bus, unsigned word, unsigned ticks) {
    for (unsigned i = 0; i < 100; ++i) {
        scan.tick(bus);
        assert(bus.out == (i < ticks ? word : 0));
    }
}

static void testEffects() {
    // Independent countdown reference using ordinary integer division.
    for (unsigned speed = 1; speed <= 12; ++speed) {
        for (unsigned brightness = 1; brightness <= 10; ++brightness) {
            Chain bus;
            DisplayScan scan;
            const unsigned full = 10*brightness - 1;
            const unsigned old[] = {0x4200,0x2020,0x1008,0x0804};
            const unsigned next[] = {0x4401,0x2001,0x1001,0x0801};
            scan.submit(hhmm(23,59,brightness,false),speed);
            frame(scan,bus,old,full);
            for (unsigned stage = 0; stage < 3; ++stage) {
                unsigned length = stage ? speed*10 : speed;
                bool alternate = false;
                for (unsigned left = length; left; --left) {
                    scan.submit(hhmm(0,0,brightness,true),speed);
                    bool changed = stage == 2 || (stage == 1 && alternate);
                    unsigned weight = changed ? length-left : left;
                    unsigned ticks = 1 + weight*(full*100/length)/100;
                    if (stage != 1 && !alternate) ticks = full;
                    if (ticks > 99) ticks = 99;
                    for (unsigned i = 0; i < 4; ++i) {
                        unsigned word = changed ? next[i] : old[i];
                        slotCheck(scan,bus,word | (i ? 0 : 0x400),ticks);
                    }
                    alternate = !alternate;
                }
            }
            frame(scan,bus,next,full);
        }
    }
    for (unsigned duty = 1; duty < 100; ++duty)
        for (unsigned n = 1; n <= 120; ++n)
            assert(detail::slope(duty,n) == duty*100/n);

    Chain bus;
    DisplayScan scan;
    const unsigned midnight[] = {0x4001,0x2001,0x1001,0x0801};
    const unsigned current[] = {0x4404,0x2001,0x1001,0x0801};
    const unsigned off[4] = {};
    const CathodeProgram autoRun{autoSelect,autoSelect,100,900};
    assert(!scan.startService(autoRun));
    scan.submit(hhmm(0,0,5,false),3);
    frame(scan,bus,midnight,49);
    scan.submit(hhmm(0,1,5,false),3);
    frame(scan,bus,midnight,49);
    slotCheck(scan,bus,midnight[0],33);
    for (int i = 1; i < 4; ++i) slotCheck(scan,bus,midnight[i],49);
    scan.submit(hhmm(0,2,5,true),0);
    frame(scan,bus,current,49);

    assert(!scan.startService({5,0,100,900}));
    assert(!scan.startService({0,10,100,900}));
    assert(!scan.startService({1,1,0,900}));
    assert(!scan.startService({1,1,100,0}));
    assert(scan.startService(autoRun));
    assert(!scan.startService(autoRun));
    for (unsigned i = 0; i < 400; ++i) {
        unsigned step = i/10 + 1;
        unsigned expected[4] = {};
        unsigned index = (step/10)%4;
        expected[index] = (0x4000u >> index) | (1u << (step%10));
        frame(scan,bus,expected,49);
    }
    scan.submit(hhmm(0,0,5,false),3);
    scan.stopService();
    assert(!scan.startService(autoRun));
    frame(scan,bus,midnight,49);
    assert(!scan.serviceRunning());

    assert(scan.startService({0,8,500,1800}));
    const unsigned all[] = {0x4100,0x2100,0x1100,0x0900};
    frame(scan,bus,all,49);
    scan.submit({},3);
    frame(scan,bus,off,0);
    assert(!scan.serviceRunning());
    scan.submit(hhmm(0,2,5,true),3);
    assert(scan.startService({autoSelect,9,100,900}));
    const unsigned second[] = {0,0x2200,0,0};
    frame(scan,bus,second,49);
    scan.reset(bus);
    assert(!scan.serviceRunning() && bus.out == 0);

    scan.submit(hhmm(0,2,5,true),3);
    assert(scan.startService({4,0,1800000,900}));
    const unsigned left[] = {0,0,0,0x0801};
    for (unsigned i = 0; i < 90000; ++i) frame(scan,bus,left,49);
    frame(scan,bus,current,49);
    assert(!scan.serviceRunning());

    detail::CathodeRun run;
    uint16_t words[4] = {};
    assert(run.start({1,autoSelect,1800000,43200}));
    for (unsigned i = 0; i < 4320000; ++i) {
        assert(run.running());
        run.frame(words);
        assert(words[0] == (0x4000 | (1 << ((1+i/180000)%10))));
    }
    assert(!run.running());
}
