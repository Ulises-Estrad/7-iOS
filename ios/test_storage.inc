    // Exercise both UI routes and the real list/stat/file adapter in a
    // private directory. Never run against a playtest profile.
    const auto prior=fs::current_path();
    const auto tmp=fs::temp_directory_path()/("seven-save-test-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(tmp));
    fs::current_path(tmp);
#ifdef _WIN32
    assert(VirtualAlloc(vm_base+0x10000,0x50000,MEM_COMMIT,PAGE_READWRITE));
#endif
    auto openAV=[&]{
        movieNamed(16);
        vm_write32(movie+0x7c3c,0x2e);
        rr7_single_player_swg(&ctx);
        assert(vm_read32(movie+0x2a60)==6 && vm_read32(movie+0x7ec0)==9);
        push(0x2a60,6); push(0x7ec0,9);
        SevenMenuPad(0);
    };
    SevenLoadName("Prior driver");
    assert(SevenApplyReset() && !strcmp(localName,"Player"));
    openAV();
    assert(SevenGraphicsHelpKey(6005016)==avKey && !SevenTakeReplay());
    assert(!SevenGraphicsDraw(&ctx) && !SevenGraphicsRevision());
    assert(SevenGraphicsHelpKey(6005015)==6005015 && SevenGraphicsHelpKey(6005016)==6005016);
    assert(seven_test_io(0,0,77,0)==0 && regular(profile/"GAME") && manualResult==1);
    assert(seven_test_io(0,1,77,0)==0);
    for (int fault : {1,2,3}) {
        assert(seven_test_io(0,0,99,fault)!=0 && manualResult==-1);
        assert(!fs::exists(nextProfile) && !fs::exists(priorProfile));
        assert(seven_test_io(0,1,77,0)==0);
    }
    // A hard exit between the two profile renames must leave one complete save.
    fs::rename(profile,priorProfile);
    fs::create_directory(nextProfile);
    std::ofstream(nextProfile/"GAME")<<"incomplete";
    SevenLoadName("Driver");
    assert(SevenApplyReset() && !fs::exists(priorProfile) && !fs::exists(nextProfile));
    assert(!strcmp(localName,"Driver"));
    assert(seven_test_io(0,1,77,0)==0);
    for (int fault : {1,2,3}) {
        SevenEnterResults();
        assert(SevenBeginRecording(1));
        assert(seven_test_io(1,0,111,fault)!=0);
        assert(recordings(false).empty() && !fs::exists(saveRoot/slotName(false,0)));
        assert(SevenGraphicsHelpKey(14006011)==recordingKey+2);
        assert(SevenBeginRecording(1));
    }
    for (int race=0;race<3;race++) {
        SevenEnterResults();
        for (int kind : {1,2}) {
            assert(SevenBeginRecording(kind));
            assert(!SevenBeginRecording(kind));
            assert(seven_test_io(kind,0,10*kind+race,0)==0);
            assert(!SevenBeginRecording(kind));
            assert(SevenGraphicsHelpKey(14006011)==recordingKey+(kind==1?1:3));
            assert(recordings(kind==2).size()==unsigned(race+1));
        }
    }
    assert(recordings(false)[1].label=="Aviator Loop");
    assert(recordings(false)[1].details.find("1:33.764")!=std::string::npos);
    openAV(); assert(SevenGraphicsDraw(&ctx));
    assert(SevenGraphicsHelpKey(6005016)==avKey+1 && SevenGraphicsRevision());
    tap(down); tap(confirm); assert(SevenTakeReplay() && !SevenTakeReplay());
    assert(!seven_test_io(1,1,11,0));
    SevenReplayTransition(1);
    assert(!SevenGraphicsRevision() && SevenGraphicsDraw(&ctx));
    SevenReplayPlaying();
    assert(!SevenGraphicsDraw(&ctx));
    openAV(); assert(SevenGraphicsDraw(&ctx)); tap(cancel);
    assert(!SevenTakeReplay() && !SevenGraphicsRevision());
    for (unsigned kind : {1u,2u}) {
        SavePage p;
        p.focus=1+kind;
        p.input(confirm);
        p.input(confirm);p.input(confirm); // defaults to NO
        assert(p.files.size()==3 && !p.ask);
        p.input(confirm);p.input(left);p.input(confirm);
        assert(p.files.size()==2 && p.row==0 && p.files[0].slot==1);
        assert(!fs::exists(saveRoot/slotName(kind==2,0)));
        // Deleting the first item leaves disk slot 1 intact. Verify the
        // selected row actually draws 01 in both recording lists.
        std::vector<uint32_t> drawn(960*540), expected(960*540);
        UiSurface view{(uint8_t*)drawn.data(),960*4,1};
        UiSurface ref{(uint8_t*)expected.data(),960*4,1};
        p.draw(view);
        draw_options_frame(ref,85,85+2*30+19);
        const auto text=std::string("01   ")+p.files[0].label;
        ref.text(180,117,text.c_str(),.70f,0xffffbf00u,.93f);
        unsigned pixels=0;
        for (int y=96;y<121;++y) for (int x=180;x<218;++x) {
            assert(view.pixel(x,y)==ref.pixel(x,y));
            if (ref.pixel(x,y)==0xffffbf00u) ++pixels;
        }
        assert(pixels>5);
    }
    openAV();assert(SevenGraphicsDraw(&ctx));
    assert(save.row==0 && save.files[0].slot==1);
    tap(confirm);assert(SevenTakeReplay());
    assert(!seven_test_io(1,1,11,0));
    SevenReplayTransition(1); SevenReplayPlaying();
    openAV();assert(SevenGraphicsDraw(&ctx));tap(down);tap(confirm);
    assert(SevenTakeReplay() && requestedReplay==2);
    assert(deleteRecording(save.files[1],false));
    assert(seven_test_io(1,1,0,0)!=0); // never fall through to 01
    SevenReplayTransition(0);assert(SevenGraphicsDraw(&ctx));tap(cancel);
    SevenEnterResults();
    assert(SevenBeginRecording(1) && !seven_test_io(1,0,55,0));
    assert(recordings(false).size()==2 && recordings(false)[0].slot==0);
    // Both cancellation and a failed, stale selection must be harmless.
    auto stale=recordings(false)[0];
    stale.bytes++;
    assert(!deleteRecording(stale,false));
    movieNamed(8); SevenMenuPad(0); requested_save_page=true;
    lastSeen=0;
    assert(!SevenGraphicsDraw(&ctx) && showingSave);
    tap(down);tap(confirm);tap(left);tap(cancel);
    assert(regular(profile/"GAME") && !progressDeleted);
    tap(confirm); tap(left); tap(confirm);
    assert(progressDeleted && !fs::exists(profile) && !strcmp(localName,"Player"));
    assert(seven_test_io(0,0,88,0)==0 && manualResult==-1 && !fs::exists(profile));
    assert(recordings(false).size()==2 && recordings(true).size()==2);
    progressDeleted=false; // next launch
    assert(applyReset() && !fs::exists(profile));
    assert(!seven_test_io(0,0,25,0) && !seven_test_io(0,1,25,0));
    std::ofstream(resetMarker)<<"reset\n";
    SevenLoadName("Old driver");
    assert(SevenApplyReset() && !fs::exists(resetMarker) && !fs::exists(profile));
    assert(!strcmp(localName,"Player"));
    assert(!seven_test_io(0,0,26,0) && applyReset() && regular(profile/"GAME"));
    for (auto entry:recordings(true)) assert(deleteRecording(entry,true));
    for (auto entry:recordings(false)) assert(deleteRecording(entry,false));
    assert(recordings(true).empty() && recordings(false).empty());
    assert(regular(profile/"GAME"));
    // Exercise real transfer sizes, embedded zeroes and changing file
    // lengths. Only the test process gets a synthetic profile and replay.
    std::vector<uint8_t> binary(100000);
    for (size_t n=0;n<binary.size();++n) binary[n]=uint8_t(n*31u+(n>>9));
    assert(!seven_test_payload(0,0,0,binary.data(),binary.size(),nullptr));
    assert(!seven_test_payload(0,1,0,binary.data(),binary.size(),nullptr));
    auto roundTrip=[&](int kind,const std::vector<uint8_t>& bytes,const char* detail) {
        const bool ghost=kind==2;
        assert(recordings(ghost).empty());
        SevenEnterResults();
        assert(SevenBeginRecording(kind) && !SevenBeginRecording(kind));
        assert(!seven_test_payload(kind,0,0,bytes.data(),bytes.size(),detail));
        assert(!SevenBeginRecording(kind));
        const auto files=recordings(ghost);
        assert(files.size()==1 && files.front().bytes==bytes.size());
        if (!ghost) {
            openAV();
            assert(SevenGraphicsDraw(&ctx) && save.files==files);
            tap(confirm);
            assert(SevenTakeReplay() && !SevenTakeReplay());
        }
        assert(!seven_test_payload(kind,1,0,bytes.data(),bytes.size(),detail));
        if (!ghost) { SevenReplayTransition(1); SevenReplayPlaying(); }
        assert(deleteRecording(files.front(),ghost) && recordings(ghost).empty());
    };
    binary.resize(5951);
    roundTrip(1,binary,"3:05.954\nCAT. 4 FIERA\nLaketop Parkway\nDriver");
    binary.resize(8753,0x55);
    roundTrip(2,binary,"9:43.948 / Single Time Attack\nCAT. 4 FIERA\nIndustrial Drive\nDriver");
    assert(!seven_test_io(0,0,26,0));

    for (unsigned kind : {1u,2u}) {
        const bool ghost=kind==2;
        for (unsigned i=0;i<100;i++) {
            auto dir=saveRoot/slotName(ghost,i);
            assert(fs::create_directory(dir));
            std::ofstream(dir/(ghost?"GHOST":"REPLAY"))<<i;
            std::ofstream(dir/"PARAM.SFO")<<"DETAIL=untouched";
        }
        auto before=recordings(ghost);
        SevenEnterResults();
        assert(before.size()==100 && SevenBeginRecording(kind));
        assert(seven_test_io(kind,0,99,0)!=0 && !recordingResult.busy);
        assert(SevenGraphicsHelpKey(14006011)==recordingKey+(ghost?6:5));
        assert(recordings(ghost)==before && deleteRecording(before[72],ghost));
        assert(SevenBeginRecording(kind) && !seven_test_io(kind,0,99,0));
        assert(recordings(ghost)[72].label=="Aviator Loop");
        const auto bad=saveRoot/slotName(ghost,1);
        assert(fs::create_directory(bad/"nested") && !deleteRecording(before[1],ghost));
        assert(fs::exists(bad/"nested"));
    }
    assert(seven_test_io(0,1,26,0)==0);
    fs::current_path(prior);
    fs::remove_all(tmp);
    puts("PASS: SDK save, reload, interrupted writes, sparse AV slots, replays, ghosts, deletion and restart");
