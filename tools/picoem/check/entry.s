.syntax unified
.thumb
 ldr r0,=0xE000EDFC
 ldr r1,=0x01000000
 str r1,[r0]
 ldr r0,=0xE0001000
 movs r1,#1
 str r1,[r0]
 ldr r1,=0x12345679
 ldr r0,=0x20000101
 bx r0
.pool
