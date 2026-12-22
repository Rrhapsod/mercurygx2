// SPDX-License-Identifier: GPL-2.0-only
/* 0.5.1 (round 104): the session input so far, written once a second (the
   buttons that changed since the last part). Physical 96 froze in Saturn
   Bomberman and its input, logged only at the stop, was lost with it; with
   these parts a frozen session replays off the console up to its last second.
   tools/input_from_log.py reads them when no complete INPUT block follows. */
void match_input_progress() {
    static uint32_t logged_session=0,logged_count=0;
    const uint16_t *b=nullptr;uint64_t first=0;uint32_t count=0,overflow=0,session=0;
    mgx_match_inputs(&b,&first,&count,&overflow,&session);
    if(!b || !session)return;
    if(session!=logged_session || count<logged_count) {logged_session=session;logged_count=0;}
    if(count==logged_count)return;
    WHBLogPrintf("INPUT part session=%u first_frame=%llu frames=%u overflow=%u",unsigned(session),
        static_cast<unsigned long long>(first),unsigned(count),unsigned(overflow));
    const uint32_t *a=mgx_match_input_axes();
    for(uint32_t k=logged_count;k<count;++k)
        if(a) {
            if(!k || b[k]!=b[k-1] || a[k]!=a[k-1])WHBLogPrintf("INPUT session=%u frame=%llu buttons=%04x axes=%08x",unsigned(session),
                static_cast<unsigned long long>(first+k),unsigned(b[k]),unsigned(a[k]));
        } else if(!k || b[k]!=b[k-1])WHBLogPrintf("INPUT session=%u frame=%llu buttons=%04x",unsigned(session),static_cast<unsigned long long>(first+k),unsigned(b[k]));
    logged_count=count;
}
// Called only after emulation stops/returns to menu, never from a callback.
void match_report() {
    MgxMatchStats stats{};mgx_match_stats(&stats);
    if(!stats.retained)return;
    {   /* Whole session input for replay off the console: one line per change
           of the buttons (INPUT), from the first frame of the session. */
        const uint16_t *b=nullptr;uint64_t first=0;uint32_t count=0,overflow=0,session=0;
        mgx_match_inputs(&b,&first,&count,&overflow,&session);
#ifdef MERCURYGX2_LOG_BATCH
        mercury::storage_log_batch(true);
#endif
        WHBLogPrintf("INPUT begin version=1 session=%u first_frame=%llu frames=%u overflow=%u",unsigned(session),
            static_cast<unsigned long long>(first),unsigned(count),unsigned(overflow));
        /* 0.4.1: analog sessions add the 3D Control Pad axes (0xXXYYRRLL) */
        const uint32_t *a=mgx_match_input_axes();
        for(uint32_t k=0;k<count;++k)
            if(a) {
                if(!k || b[k]!=b[k-1] || a[k]!=a[k-1])WHBLogPrintf("INPUT session=%u frame=%llu buttons=%04x axes=%08x",unsigned(session),
                    static_cast<unsigned long long>(first+k),unsigned(b[k]),unsigned(a[k]));
            } else if(!k || b[k]!=b[k-1])WHBLogPrintf("INPUT session=%u frame=%llu buttons=%04x",unsigned(session),static_cast<unsigned long long>(first+k),unsigned(b[k]));
#ifdef MERCURYGX2_LOG_BATCH
        mercury::storage_log_batch(false);
#endif
        WHBLogPrintf("INPUT end session=%u frames=%u",unsigned(session),unsigned(count));
    }
    const auto n=[](uint64_t v) {return static_cast<unsigned long long>(v);};
    const auto us=[](uint64_t v) {return static_cast<unsigned long long>(mgx_perf_us(v));};
    const auto dump_start=OSGetSystemTime();
    WHBLogPrintf("MATCH begin version=1 retained=%u recorded=%llu overwritten=%llu capacity=%u detail_stride=16 costs_inclusive=1",
        stats.retained,n(stats.recorded),n(stats.overwritten),MGX_MATCH_CAPACITY);
#ifdef MERCURYGX2_LOG_BATCH
    // Physical test48: ~9000 lines flushed one by one froze ZL+ZR+MINUS and PLUS
    // for seconds. Batch them (128KiB writes); the "MATCH end" line flushes.
    mercury::storage_log_batch(true);
#endif
    MgxMatchFrame f{};
    while(mgx_match_pop(&f)) {
        WHBLogPrintf("MATCH frame session=%u frame=%llu flags=%u start_us=%llu gap_us=%llu active_us=%llu core_us=%llu buttons=%04x pressed=%04x released=%04x clocks=%llu",
            unsigned(f.session),n(f.frame),unsigned(f.flags),us(f.start),us(f.gap),us(f.active),us(f.core),
            unsigned(f.buttons),unsigned(f.pressed),unsigned(f.released),n(f.clock_reads));
        if(f.pressed || f.released || (f.flags&MGX_MATCH_ABORTED))
            WHBLogPrintf("MATCH input session=%u frame=%llu raw=%08x,%08x,%08x,%08x",unsigned(f.session),n(f.frame),
                unsigned(f.raw[0]),unsigned(f.raw[1]),unsigned(f.raw[2]),unsigned(f.raw[3]));
        WHBLogPrintf("MATCH costs session=%u frame=%llu compile_us=%llu compile_calls=%u disc_us=%llu disc_calls=%u",
                unsigned(f.session),n(f.frame),us(f.compile_ticks),unsigned(f.compile_calls),us(f.disc_ticks),unsigned(f.disc_calls));
        if(f.flags&MGX_MATCH_SAMPLED) {
            WHBLogPrintf("MATCH detail session=%u frame=%llu msh2_us=%llu ssh2_us=%llu vdp1_us=%llu vdp2_us=%llu titan_us=%llu cd_us=%llu finish_us=%llu",
                unsigned(f.session),n(f.frame),us(f.exclusive[MGX_PERF_MASTER]),us(f.exclusive[MGX_PERF_SLAVE]),
                us(f.exclusive[MGX_PERF_VDP1]),us(f.exclusive[MGX_PERF_VDP2]),us(f.exclusive[MGX_PERF_TITAN]),
                us(f.exclusive[MGX_PERF_CD]),us(f.exclusive[MGX_PERF_FINISH]));
            WHBLogPrintf("MATCH video session=%u frame=%llu erase=%llu memory=%llu prepare=%llu plan_inclusive=%llu rows=%llu convert=%llu submit=%llu wait=%llu reference=%llu fallback=%llu layer_build=%llu layer_gpu=%llu frame_begin=%llu",
                unsigned(f.session),n(f.frame),us(f.video[0]),us(f.video[1]),us(f.video[2]),us(f.video[3]),us(f.video[4]),
                us(f.video[5]),us(f.video[6]),us(f.video[7]),us(f.video[8]),us(f.video[9]),
                us(f.video[MGX_VIDEO_LAYER_BUILD]),us(f.video[MGX_VIDEO_LAYER_GPU]),us(f.video[MGX_VIDEO_FRAME_BEGIN]));
        }
    }
#ifdef MERCURYGX2_LOG_BATCH
    mercury::storage_log_batch(false);
#endif
    WHBLogPrintf("MATCH end recorded=%llu overwritten=%llu",n(stats.recorded),n(stats.overwritten));
    // Includes the flush done by the line above; printed after it on purpose.
    WHBLogPrintf("MATCH dump us=%llu batched=%u",static_cast<unsigned long long>(OSTicksToMicroseconds(OSGetSystemTime()-dump_start)),
#ifdef MERCURYGX2_LOG_BATCH
        1u
#else
        0u
#endif
    );
}
