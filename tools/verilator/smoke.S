# Build with make smoke-elf. No C runtime or board support required.
.section .reset,"ax"
.globl _start
_start:
    lui t0,4
    jr t0

.text
.globl probe, passed, failed
probe:
    li s1,0x10000
    li s2,0x12345678
    sw s2,0(s1)
    # Read a conflicting cache line 8 KiB away, then fetch the stored word again.
    li s3,0x12000
    lw s4,0(s3)
    lw s5,0(s1)
    bne s5,s2,failed
    li t1,0x80001c00
    lw t2,0(t1)
    li t3,127
    bne t2,t3,failed
    lw t2,4(t1)
    srli t2,t2,16
    li t3,0x5a33
    bne t2,t3,failed
passed:
    li t2,10
    j signal
failed:
    li t2,15
signal:
    lui t1,0xc0000
    sw t2,0(t1)
    j .
