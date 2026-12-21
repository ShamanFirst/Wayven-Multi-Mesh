    .text
// void s3_fir8(const int16_t *x, int16_t *out, int blocks, const int16_t *h, int taps, int step_bytes, int centre)
// centre != 0: one more tap taken from x + centre bytes
    .align 4
    .global s3_fir8
    .type s3_fir8,@function
s3_fir8:
    entry a1,32
    l32i a15,a1,32
    movi a14,15
.Lf_blk:
    ee.zero.qacc
    mov a8,a2
    addi a10,a2,16
    mov a9,a5
    loopnez a6,.Lf_end
    ee.vldbc.16.ip q2,a9,2
    ee.ld.128.usar.xp q0,a8,a7
    ee.vld.128.xp q1,a10,a7
    ee.src.q q0,q0,q1
    ee.vmulas.s16.qacc q0,q2
.Lf_end:
    beqz a15,.Lf_out
    add a8,a2,a15
    ee.vldbc.16.ip q2,a9,2
    ee.ld.128.usar.ip q0,a8,16
    ee.vld.128.ip q1,a8,0
    ee.src.q q0,q0,q1
    ee.vmulas.s16.qacc q0,q2
.Lf_out:
    ee.srcmb.s16.qacc q3,a14,0
    ee.vst.128.ip q3,a3,16
    addi a2,a2,16
    addi a4,a4,-1
    bnez a4,.Lf_blk
    retw

// void s3_widen(const int8_t *in, int16_t *out, int blocks)
    .align 4
    .global s3_widen
    .type s3_widen,@function
s3_widen:
    entry a1,32
    loopnez a4,.Lw_end
    ee.ld.128.usar.ip q1,a2,16
    ee.vld.128.ip q2,a2,0
    ee.src.q q1,q1,q2
    ee.zero.q q0
    ee.vzip.8 q0,q1
    ee.vst.128.ip q0,a3,16
    ee.vst.128.ip q1,a3,16
.Lw_end:
    retw

// void s3_narrow(const int16_t *in, int8_t *out, int blocks, const int16_t *half)   in, out aligned to 16
    .align 4
    .global s3_narrow
    .type s3_narrow,@function
s3_narrow:
    entry a1,32
    ee.vldbc.16 q3,a5
    loopnez a4,.Ln_end
    ee.vld.128.ip q0,a2,16
    ee.vld.128.ip q1,a2,16
    ee.vadds.s16 q0,q0,q3
    ee.vadds.s16 q1,q1,q3
    ee.vunzip.8 q0,q1
    ee.vst.128.ip q1,a3,16
.Ln_end:
    retw

// void s3_decimate(const int16_t *x, int16_t *out, int n, const int16_t *h)   h aligned to 16
    .align 4
    .global s3_decimate
    .type s3_decimate,@function
s3_decimate:
    entry a1,32
    ee.vld.128.ip q4,a5,16
    ee.vld.128.ip q5,a5,16
    ee.vld.128.ip q6,a5,16
    loopnez a4,.Ld_end
    mov a8,a2
    ee.zero.accx
    ee.ld.128.usar.ip q0,a8,16
    ee.vld.128.ip q1,a8,16
    ee.vld.128.ip q2,a8,16
    ee.vld.128.ip q3,a8,16
    ee.src.q q0,q0,q1
    ee.vmulas.s16.accx q0,q4
    ee.src.q q1,q1,q2
    ee.vmulas.s16.accx q1,q5
    ee.src.q q2,q2,q3
    ee.vmulas.s16.accx q2,q6
    movi a9,15
    ee.srs.accx a10,a9,0
    s16i a10,a3,0
    addi a3,a3,4
    addi a2,a2,8
.Ld_end:
    retw

// uint32_t s3_dechirp(const int16_t *x, const int16_t *up, const int16_t *up2, int16_t *a, int16_t *b, int n)
    .align 4
    .global s3_dechirp
    .type s3_dechirp,@function
s3_dechirp:
    entry a1,32
    movi a8,14
    wsr.sar a8
    ee.zero.accx
    srli a7,a7,2
    loopnez a7,.Lc_end
    ee.ld.128.usar.ip q0,a2,16
    ee.vld.128.ip q1,a2,16
    ee.vld.128.ip q2,a2,0
    ee.src.q q0,q0,q1
    ee.src.q q1,q1,q2
    ee.vunzip.32 q0,q1
    ee.vmulas.s16.accx q0,q0
    ee.vld.128.ip q3,a3,16
    ee.vld.128.ip q4,a4,16
    ee.cmul.s16 q5,q0,q3,0
    ee.cmul.s16 q5,q0,q3,1
    ee.cmul.s16 q6,q0,q4,0
    ee.cmul.s16 q6,q0,q4,1
    ee.vst.128.ip q5,a5,16
    ee.vst.128.ip q6,a6,16
.Lc_end:
    movi a9,10
    ee.srs.accx a2,a9,0
    retw

// void s3_cmul(const int16_t *x, const int16_t *w, int16_t *out, int blocks)   out aligned
    .align 4
    .global s3_cmul
    .type s3_cmul,@function
s3_cmul:
    entry a1,32
    movi a8,15
    wsr.sar a8
    loopnez a5,.Lm_end
    ee.ld.128.usar.ip q0,a2,16
    ee.vld.128.ip q1,a2,0
    ee.src.q q0,q0,q1
    ee.ld.128.usar.ip q2,a3,16
    ee.vld.128.ip q3,a3,0
    ee.src.q q2,q2,q3
    ee.cmul.s16 q4,q0,q2,0
    ee.cmul.s16 q4,q0,q2,1
    ee.vst.128.ip q4,a4,16
.Lm_end:
    retw
