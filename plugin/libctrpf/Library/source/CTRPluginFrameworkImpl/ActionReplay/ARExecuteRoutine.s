.arm
.fpu vfp
.align(4)
.syntax unified

.macro FUNCTION name
    .section .text.\name
    .global \name
    .type \name, %function
    .align 2
\name:
.endm

FUNCTION    AR__ExecuteRoutine
    stmfd   sp!, {r0-r12, lr}
    vpush   {d0-d15}
    ldr     r2, =stackBak
    str     sp, [r2]

    ldmia   r0, {r4-r10, sp}
    blx     r1

    ldr     r0, =stackBak
    ldr     sp, [r0]
    vpop    {d0-d15}
    ldmfd   sp!, {r0-r12, pc}
@ End of function AR__ExecuteRoutine

stackBak:
    .word 0
