@ mixtest.s - a test program for mGBA's mixes (doc/mixes.md).
@
@ An emulator test program: it boots in mGBA but not on hardware (no Nintendo logo).
@ It plays its own tunes with a sound engine that keeps its state in memory the way that
@ the GBA's most used one (MP2K, "Sappy") does, so that mixes know its songs:
@   song 0, 1  tunes that loop, on player 0       song 2  a sound effect, on player 1
@ Keys: A plays the sound effect, B changes the tune, R pauses it, L fades it out or in, and
@ Start shows a "cutscene": the word at 0x02004000 is 1 and the background is red, until
@ Start is pressed again or 600 frames later. The background is 512 pixels wide and scrolls.
@ Build with build.sh (GNU binutils for arm-none-eabi).
    .syntax unified
    .cpu arm7tdmi
    .arm
    .section .text, "ax"
    .global _start

    .equ IO,        0x04000000
    .equ PALETTE,   0x05000000
    .equ VRAM,      0x06000000
    .equ OAM,       0x07000000
    .equ INFO,      0x02000000      @ the engine's state; channels of 0x40 bytes from 0x50
    .equ PLAYER0,   0x02001000
    .equ PLAYER1,   0x02001100
    .equ TRACKS0,   0x02002000
    .equ TRACKS1,   0x02002800
    .equ PSG,       0x02003000
    .equ CUTSCENE,  0x02004000
    .equ STATE,     0x02004100      @ +0 frame, +4 last keys, +8 tune, +C cutscene frames,
                                    @ +10 effect frames, +14 which buffer, +18 volume
    .equ BUFFERS,   0x02005000      @ two of 256 bytes
    .equ MAGIC,     0x68736D53
    .equ SAMPLES,   224             @ in a frame, at 13379 Hz

_start:
    b     main
    .space 156
    .ascii "MIXTEST     "
    .ascii "AMXE"
    .ascii "00"
    .byte 0x96
    .byte 0, 0
    .space 7
    .byte 0, 0
    .space 2

main:
    @ picture: mode 0, background 0 of 64 by 32 tiles and sprites
    ldr   r0, =PALETTE
    ldr   r1, =palette
    mov   r2, #16
1:  ldrh  r3, [r1], #2
    strh  r3, [r0], #2
    subs  r2, r2, #1
    bne   1b
    ldr   r0, =PALETTE + 0x202
    ldr   r1, =0x03FF
    strh  r1, [r0]
    @ tiles 1 to 4: plain colours 1 to 4 with an edge of colour 5
    ldr   r0, =VRAM + 32
    ldr   r4, =0x11111111
    mov   r5, #1
2:  mul   r6, r4, r5
    mov   r2, #7
3:  str   r6, [r0], #4
    subs  r2, r2, #1
    bne   3b
    ldr   r7, =0x55555555
    str   r7, [r0], #4
    add   r5, r5, #1
    cmp   r5, #5
    bne   2b
    @ a sprite tile
    ldr   r0, =VRAM + 0x10000 + 32
    mov   r2, #8
4:  str   r4, [r0], #4
    subs  r2, r2, #1
    bne   4b
    @ the map, at block 8: the tile is 1 + ((x / 4 + y / 4) & 3), x from 0 to 63
    ldr   r0, =VRAM + 0x4000
    mov   r1, #0                    @ y, then the second screen's
5:  mov   r2, #0
6:  and   r3, r1, #31
    mov   r3, r3, lsr #2
    add   r3, r3, r2, lsr #2
    tst   r1, #32
    addne r3, r3, #8
    and   r3, r3, #3
    add   r3, r3, #1
    strh  r3, [r0], #2
    add   r2, r2, #1
    cmp   r2, #32
    bne   6b
    add   r1, r1, #1
    cmp   r1, #64
    bne   5b
    @ hide all sprites but one
    ldr   r0, =OAM
    mov   r1, #0x200
    mov   r2, #128
7:  str   r1, [r0], #8
    subs  r2, r2, #1
    bne   7b
    mov   r0, #IO
    ldr   r1, =0x4800               @ BG0: map block 8, 64x32
    strh  r1, [r0, #8]
    ldr   r1, =0x1140
    strh  r1, [r0]

    @ the engine's state
    ldr   r0, =INFO
    mov   r1, #0
    ldr   r2, =0x5400 / 4
8:  str   r1, [r0], #4
    subs  r2, r2, #1
    bne   8b
    ldr   r0, =INFO
    ldr   r1, =MAGIC
    str   r1, [r0]
    mov   r2, #7
    strb  r2, [r0, #0xB]
    ldr   r2, =13379
    str   r2, [r0, #0x14]
    ldr   r2, =PSG
    str   r2, [r0, #0x1C]
    ldr   r2, =PLAYER0
    str   r2, [r0, #0x24]
    str   r1, [r2, #0x34]
    ldr   r3, =PLAYER1
    str   r3, [r2, #0x3C]
    str   r1, [r3, #0x34]
    ldr   r2, =0x03007FF0
    str   r0, [r2]
    ldr   r0, =STATE
    mov   r1, #64
    str   r1, [r0, #0x18]

    @ sound: FIFO A to the right and B to the left, with timer 0
    mov   r0, #IO
    mov   r1, #0x80
    strh  r1, [r0, #0x84]
    ldr   r1, =0xA90E
    strh  r1, [r0, #0x82]
    ldr   r1, =0x4200
    strh  r1, [r0, #0x88]
    ldr   r1, =0x10000 - 1254
    orr   r1, r1, #0x00800000
    str   r1, [r0, #0x100]

    mov   r0, #0
    bl    start_song

frame:
    @ wait for the vertical blank
    mov   r0, #IO
1:  ldrh  r1, [r0, #6]
    cmp   r1, #160
    beq   1b
2:  ldrh  r1, [r0, #6]
    cmp   r1, #160
    bne   2b
    bl    play_buffer
    bl    keys
    bl    tunes
    bl    mix
    bl    scene
    b     frame

@ Starts song r0
start_song:
    ldr   r1, =song_table
    ldr   r1, [r1, r0, lsl #3]
    cmp   r0, #2
    ldreq r2, =PLAYER1
    ldreq r3, =TRACKS1
    ldrne r2, =PLAYER0
    ldrne r3, =TRACKS0
    str   r1, [r2]
    mov   r1, #1
    str   r1, [r2, #4]
    strb  r1, [r2, #8]
    mov   r1, #0
    str   r1, [r2, #0xC]
    str   r3, [r2, #0x2C]
    mov   r1, #0x80
    strb  r1, [r3]
    ldr   r1, =STATE
    ldr   r1, [r1, #0x18]
    strb  r1, [r3, #0x13]
    bx    lr

keys:
    push  {r4-r6, lr}
    ldr   r4, =STATE
    mov   r0, #IO
    add   r0, r0, #0x100
    ldrh  r1, [r0, #0x30]
    mvn   r1, r1
    ldr   r2, =0x3FF
    and   r1, r1, r2
    ldr   r2, [r4, #4]
    str   r1, [r4, #4]
    bic   r5, r1, r2                @ the keys that were just pressed
    tst   r5, #1                    @ A
    beq   1f
    mov   r0, #24
    str   r0, [r4, #0x10]
    mov   r0, #2
    bl    start_song
1:  tst   r5, #2                    @ B
    beq   2f
    ldr   r0, [r4, #8]
    eor   r0, r0, #1
    str   r0, [r4, #8]
    bl    start_song
2:  tst   r5, #0x100                @ R
    beq   3f
    ldr   r1, =PLAYER0
    ldr   r0, [r1, #4]
    eor   r0, r0, #0x80000000
    str   r0, [r1, #4]
3:  tst   r5, #0x200                @ L
    beq   4f
    ldr   r0, [r4, #0x18]
    eor   r0, r0, #64
    str   r0, [r4, #0x18]
4:  ldr   r1, =TRACKS0              @ the fade
    ldrb  r0, [r1, #0x13]
    ldr   r2, [r4, #0x18]
    cmp   r0, r2
    addlt r0, r0, #1
    subgt r0, r0, #1
    strb  r0, [r1, #0x13]
    ldr   r0, [r4, #0xC]            @ the cutscene
    cmp   r0, #0
    subne r0, r0, #1
    tst   r5, #8
    beq   5f
    cmp   r0, #0
    ldreq r0, =600
    movne r0, #0
5:  str   r0, [r4, #0xC]
    cmp   r0, #0
    movne r0, #1
    ldr   r1, =CUTSCENE
    str   r0, [r1]
    pop   {r4-r6, pc}

@ Moves the songs on, and sets the notes of their channels
tunes:
    push  {r4-r7, lr}
    ldr   r4, =STATE
    ldr   r5, =PLAYER0
    ldr   r6, =INFO + 0x50
    ldr   r0, [r5, #4]
    cmp   r0, #1
    movne r1, #0
    strbne r1, [r6]
    bne   1f
    ldr   r1, [r5, #0xC]
    add   r2, r1, #2
    cmp   r2, #256                  @ round again
    movge r2, #32
    str   r2, [r5, #0xC]
    mov   r1, r1, lsr #5
    ldr   r2, =notes
    ldr   r3, [r4, #8]
    add   r2, r2, r3, lsl #5
    ldr   r2, [r2, r1, lsl #2]
    str   r2, [r6, #0x20]
    ldr   r0, =wave_tune
    ldr   r1, =TRACKS0
    ldrb  r2, [r1, #0x13]
    bl    set_channel
1:  add   r6, r6, #0x40
    ldr   r5, =PLAYER1
    ldr   r0, [r4, #0x10]
    cmp   r0, #0
    beq   2f
    subs  r0, r0, #1
    str   r0, [r4, #0x10]
    moveq r1, #0x80000000
    streq r1, [r5, #4]
    moveq r1, #0
    strbeq r1, [r6]
    beq   2f
    ldr   r1, [r5, #0xC]
    add   r1, r1, #2
    str   r1, [r5, #0xC]
    ldr   r2, =8000
    mov   r3, #200
    mul   r0, r3, r0
    add   r2, r2, r0
    str   r2, [r6, #0x20]
    ldr   r0, =wave_effect
    ldr   r1, =TRACKS1
    mov   r2, #64
    bl    set_channel
2:  pop   {r4-r7, pc}

@ r0 wave, r1 track, r2 volume to 64, r6 channel
set_channel:
    str   r1, [r6, #0x2C]
    mov   r2, r2, lsl #1
    strb  r2, [r6, #0xA]
    strb  r2, [r6, #0xB]
    ldrb  r3, [r6]
    ldr   r1, [r6, #0x24]
    cmp   r1, r0
    cmpeq r3, #0x12
    bxeq  lr
    str   r0, [r6, #0x24]
    mov   r3, #0x12
    strb  r3, [r6]
    ldr   r3, [r0, #12]
    str   r3, [r6, #0x18]
    mov   r3, #0
    str   r3, [r6, #0x1C]
    bx    lr

@ Adds up two channels. Both sides are the same.
mix:
    push  {r4-r11, lr}
    ldr   r0, =STATE
    ldr   r1, [r0, #0x14]
    eor   r1, r1, #1
    str   r1, [r0, #0x14]
    ldr   r11, =BUFFERS
    add   r11, r11, r1, lsl #8
    mov   r0, r11
    mov   r1, #0
    mov   r2, #SAMPLES / 4
1:  str   r1, [r0], #4
    subs  r2, r2, #1
    bne   1b
    ldr   r10, =INFO + 0x50
    mov   r9, #2
2:  ldrb  r0, [r10]
    cmp   r0, #0
    beq   5f
    ldr   r0, [r10, #0x24]          @ the wave
    ldr   r1, [r0, #12]             @ its size
    add   r2, r0, #16
    add   r2, r2, r1                @ its end
    ldr   r3, [r10, #0x18]          @ how many samples are left
    ldr   r4, [r10, #0x1C]          @ the fraction, of 2^23
    ldr   r5, [r10, #0x20]
    ldr   r6, =627                  @ 2^23 / 13379
    mul   r5, r6, r5
    ldrb  r6, [r10, #0xA]
    mov   r7, #SAMPLES
    mov   r8, r11
3:  sub   r12, r2, r3
    ldrsb r12, [r12]
    mul   r12, r6, r12
    ldrsb r0, [r8]
    add   r12, r0, r12, asr #8
    strb  r12, [r8], #1
    add   r4, r4, r5
    sub   r3, r3, r4, lsr #23
    bic   r4, r4, #0xFF000000
    bic   r4, r4, #0x00800000
4:  cmp   r3, #0
    addle r3, r3, r1
    ble   4b
    subs  r7, r7, #1
    bne   3b
    str   r3, [r10, #0x18]
    str   r4, [r10, #0x1C]
5:  add   r10, r10, #0x40
    subs  r9, r9, #1
    bne   2b
    pop   {r4-r11, pc}

@ Plays what mix made last. A timer of 1254 cycles gives just 224 samples in a frame.
play_buffer:
    mov   r0, #IO
    mov   r1, #0
    str   r1, [r0, #0xC4]
    str   r1, [r0, #0xD0]
    ldr   r1, =STATE
    ldr   r1, [r1, #0x14]
    ldr   r2, =BUFFERS
    add   r2, r2, r1, lsl #8
    ldr   r3, =0xB6400004
    add   r1, r0, #0xA0
    str   r2, [r0, #0xBC]
    str   r1, [r0, #0xC0]
    str   r3, [r0, #0xC4]
    add   r1, r1, #4
    str   r2, [r0, #0xC8]
    str   r1, [r0, #0xCC]
    str   r3, [r0, #0xD0]
    bx    lr

scene:
    ldr   r1, =STATE
    ldr   r0, [r1]
    add   r0, r0, #1
    str   r0, [r1]
    mov   r2, #IO
    mov   r3, r0, lsr #1
    strh  r3, [r2, #0x10]
    ldr   r2, =OAM
    and   r3, r0, #0xFF
    orr   r3, r3, #0x4000
    mov   r3, r3, lsl #16
    orr   r3, r3, #72
    str   r3, [r2]
    mov   r3, #1
    strh  r3, [r2, #4]
    ldr   r0, [r1, #0xC]
    cmp   r0, #0
    ldreq r0, =0x7C00
    ldrne r0, =0x001F
    ldr   r2, =PALETTE
    strh  r0, [r2, #2]
    bx    lr

    .pool

    .align 2
@ What m4aSongNumStart looks like in games, which is how mGBA finds the table of songs
song_num_start:
    .byte 0x00, 0xB5, 0x00, 0x04, 0x07, 0x4A, 0x08, 0x49, 0x40, 0x0B, 0x40, 0x18, 0x83, 0x88
    .byte 0x59, 0x00, 0xC9, 0x18, 0x89, 0x00, 0x89, 0x18, 0x0A, 0x68, 0x01, 0x68, 0x10, 0x1C
    .byte 0x00, 0xF0, 0x00, 0xF8, 0x01, 0xBC, 0x00, 0x47
    .word player_table
    .word song_table
player_table:
    .word PLAYER0, TRACKS0, 1
    .word PLAYER1, TRACKS1, 1
song_table:
    .word song0, 0
    .word song1, 0
    .word song2, 0x00010001
    .word 0, 0

song0:
    .byte 1, 0, 0, 0
    .word 0
    .word track_loop
song1:
    .byte 1, 0, 0, 0
    .word 0
    .word track_loop1
song2:
    .byte 1, 0, 0, 0
    .word 0
    .word track_end
track_loop:
    .byte 0xBC, 0x00, 0xB0, 0xB2
    .word track_loop
    .byte 0xB1
    .align 2
track_loop1:
    .byte 0xBC, 0x00, 0xB0, 0xB2
    .word track_loop1
    .byte 0xB1
    .align 2
track_end:
    .byte 0xBC, 0x00, 0x98, 0xB1

    .align 2
@ Samples in a second, of waves of 32 in a period
notes:
    .word 8448, 10560, 12672, 16896, 12672, 10560, 8448, 6336       @ tune 0: 264 Hz, ...
    .word 14080, 11264, 9387, 7040, 9387, 11264, 14080, 9387        @ tune 1: 440 Hz, ...

wave_tune:
    .hword 0, 0x4000
    .word 0, 0, 32
    .byte 0, 18, 35, 50, 64, 75, 83, 88, 90, 88, 83, 75, 64, 50, 35, 18
    .byte 0, -18, -35, -50, -64, -75, -83, -88, -90, -88, -83, -75, -64, -50, -35, -18
wave_effect:
    .hword 0, 0x4000
    .word 0, 0, 8
    .byte 0, 60, 85, 60, 0, -60, -85, -60

    .align 2
palette:
    .hword 0x0000, 0x7C00, 0x03E0, 0x4210, 0x7FE0, 0x7FFF, 0, 0
    .hword 0, 0, 0, 0, 0, 0, 0, 0
