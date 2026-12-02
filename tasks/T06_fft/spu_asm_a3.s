# T06 attempt 3. Complex stores are 16-byte read-modify-write via shufb.
	.text
	.align	3
	.global	cb_kernel
	.type	cb_kernel, @function
cb_kernel:
	or	$80, $0, $0
	ilhu	$16, -1
	iohl	$16, -1
	lqd	$4, 32($3)
	shlqbyi	$4, $4, 12
	and	$4, $4, $16
	lqd	$5, 0($3)
	shlqbyi	$5, $5, 12
	and	$5, $5, $16
	lqd	$6, 16($3)
	and	$6, $6, $16
	lqd	$7, 48($3)
	shlqbyi	$8, $7, 4
	and	$8, $8, $16
	lqd	$20, 64($3)
	and	$10, $20, $16
	shlqbyi	$11, $20, 4
	and	$11, $11, $16
	lqd	$21, 96($3)
	and	$14, $21, $16
	shlqbyi	$15, $21, 4
	and	$15, $15, $16
	ilhu	$17, maskL@h
	iohl	$17, maskL@l
	lqd	$17, 0($17)
	ilhu	$19, maskR@h
	iohl	$19, maskR@l
	lqd	$19, 0($19)
	or	$24, $8, $8
	il	$26, 0
	il	$25, 0
	il	$27, 31
divloop:
	shli	$25, $25, 1
	shli	$26, $26, 1
	rotmi	$28, $24, -31
	andi	$28, $28, 1
	or	$25, $25, $28
	shli	$24, $24, 1
	clgt	$29, $6, $25
	brnz	$29, divnosub
	sf	$25, $6, $25
	ori	$26, $26, 1
divnosub:
	ai	$27, $27, -1
	ceqi	$29, $27, -1
	brz	$29, divloop
	and	$26, $26, $16
	and	$25, $25, $16
	clgt	$29, $25, $5
	brz	$29, noremain
	ai	$31, $26, 1
	br	begincalc
noremain:
	or	$31, $26, $26
begincalc:
	il	$32, 0
	il	$33, 0
accbegin:
	ceq	$29, $33, $5
	brnz	$29, haveslice
	clgt	$29, $25, $33
	brz	$29, addq
	ai	$34, $26, 1
	a	$32, $32, $34
	br	accnext
addq:
	a	$32, $32, $26
accnext:
	ai	$33, $33, 1
	br	accbegin
haveslice:
	ceqi	$29, $31, 0
	brnz	$29, done
	il	$46, 0
	or	$47, $4, $4
logloop:
	rotmi	$47, $47, -1
	ceqi	$29, $47, 0
	brnz	$29, logdone
	ai	$46, $46, 1
	br	logloop
logdone:
	ai	$48, $46, -1
	ai	$46, $48, 3
	il	$65, 1
	il	$66, 2
	brsl	$0, make_tw
	il	$40, 0
batch:
	ceq	$29, $40, $31
	brnz	$29, done
	a	$41, $32, $40
	shl	$18, $41, $46
	or	$60, $10, $10
	or	$61, $11, $11
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	shli	$43, $4, 3
	ilhu	$62, buf@h
	iohl	$62, buf@l
	il	$63, 64
	brsl	$0, dma_chunk
	brsl	$0, fft_ls
	shl	$18, $41, $46
	or	$60, $14, $14
	or	$61, $15, $15
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	shli	$43, $4, 3
	ilhu	$62, buf@h
	iohl	$62, buf@l
	il	$63, 32
	brsl	$0, dma_chunk
	ai	$40, $40, 1
	br	batch
done:
	il	$3, 0
	bi	$80
dma_chunk:
	or	$93, $0, $0
dloop:
	ceqi	$29, $43, 0
	brnz	$29, ddone
	il	$45, 16384
	clgt	$29, $43, $45
	brnz	$29, dbig
	or	$45, $43, $43
dbig:
	or	$73, $43, $43
	or	$43, $45, $45
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	a	$62, $62, $45
	cg	$22, $61, $45
	a	$61, $61, $45
	a	$60, $60, $22
	sf	$43, $45, $73
	br	dloop
ddone:
	bi	$93
dma_issue:
	wrch	16, $62
	wrch	17, $60
	wrch	18, $61
	wrch	19, $43
	wrch	20, $65
	wrch	21, $63
	bi	$0
dma_wait:
	wrch	22, $66
	il	$64, 2
	wrch	23, $64
	rdch	$64, 24
	bi	$0
# $73 byte offset, $60 re, $61 im, $58 base. 16-byte RMW.
store_cx:
	rotqbyi	$64, $61, 12
	or	$60, $60, $64
	lqx	$67, $58, $73
	andi	$68, $73, 8
	ceqi	$29, $68, 0
	brz	$29, store_hi
	shufb	$67, $60, $67, $17
	br	store_st
store_hi:
	shufb	$67, $60, $67, $19
store_st:
	stqx	$67, $58, $73
	bi	$0
load_cx:
	lqx	$60, $58, $73
	andi	$68, $73, 8
	ceqi	$29, $68, 0
	brnz	$29, load_lo
	rotqbyi	$60, $60, 8
load_lo:
	rotqbyi	$61, $60, 4
	bi	$0
make_tw:
	or	$90, $0, $0
	il	$70, 0
	rotmi	$71, $4, -1
	il	$49, 127
	sf	$49, $48, $49
	shli	$49, $49, 23
twloop:
	ceq	$29, $70, $71
	brnz	$29, twdone
	csflt	$50, $70, 0
	fm	$50, $50, $49
	ilhu	$53, 0xc0c9
	iohl	$53, 0x0fdb
	fm	$50, $50, $53
	fm	$54, $50, $50
	ilhu	$53, 0x3f00
	iohl	$53, 0x0000
	fm	$55, $54, $53
	ilhu	$53, 0x3f80
	iohl	$53, 0x0000
	fs	$56, $53, $55
	ilhu	$53, 0x3d2a
	iohl	$53, 0xaaab
	fm	$55, $54, $54
	fm	$55, $55, $53
	fa	$56, $56, $55
	ilhu	$53, 0x3c08
	iohl	$53, 0x8889
	fm	$55, $54, $54
	fm	$55, $55, $54
	fm	$55, $55, $53
	fs	$56, $56, $55
	ilhu	$53, 0x3e2a
	iohl	$53, 0xaaab
	fm	$55, $54, $50
	fm	$55, $55, $53
	fs	$57, $50, $55
	ilhu	$53, 0x3c08
	iohl	$53, 0x8889
	fm	$55, $54, $54
	fm	$55, $55, $50
	fm	$55, $55, $53
	fa	$57, $57, $55
	shli	$73, $70, 3
	ilhu	$58, tw@h
	iohl	$58, tw@l
	or	$60, $56, $56
	or	$61, $57, $57
	brsl	$0, store_cx
	ai	$70, $70, 1
	br	twloop
twdone:
	bi	$90
fft_ls:
	or	$92, $0, $0
	ilhu	$58, buf@h
	iohl	$58, buf@l
	il	$70, 1
	il	$71, 0
brloop:
	clgt	$29, $4, $70
	brz	$29, brdone
	rotmi	$72, $4, -1
brinner:
	and	$29, $71, $72
	brz	$29, brxor
	xor	$71, $71, $72
	rotmi	$72, $72, -1
	br	brinner
brxor:
	xor	$71, $71, $72
	clgt	$29, $71, $70
	brz	$29, brnext
	shli	$73, $70, 3
	brsl	$0, load_cx
	or	$94, $60, $60
	or	$95, $61, $61
	shli	$73, $71, 3
	brsl	$0, load_cx
	or	$96, $60, $60
	or	$97, $61, $61
	shli	$73, $70, 3
	or	$60, $96, $96
	or	$61, $97, $97
	brsl	$0, store_cx
	shli	$73, $71, 3
	or	$60, $94, $94
	or	$61, $95, $95
	brsl	$0, store_cx
brnext:
	ai	$70, $70, 1
	br	brloop
brdone:
	il	$75, 2
lenloop:
	clgt	$29, $75, $4
	brnz	$29, fftdone
	rotmi	$76, $75, -1
	il	$77, 0
	or	$78, $4, $4
steploop:
	clgt	$29, $75, $78
	brnz	$29, stepdone
	sf	$78, $75, $78
	ai	$77, $77, 1
	br	steploop
stepdone:
	il	$79, 0
ilp:
	clgt	$29, $4, $79
	brz	$29, lennext
	il	$71, 0
klp:
	clgt	$29, $76, $71
	brz	$29, inext
	mpy	$72, $71, $77
	shli	$73, $72, 3
	ilhu	$58, tw@h
	iohl	$58, tw@l
	brsl	$0, load_cx
	or	$84, $60, $60
	or	$85, $61, $61
	a	$72, $79, $71
	shli	$73, $72, 3
	ilhu	$58, buf@h
	iohl	$58, buf@l
	brsl	$0, load_cx
	or	$86, $60, $60
	or	$87, $61, $61
	a	$74, $72, $76
	shli	$73, $74, 3
	brsl	$0, load_cx
	fm	$88, $60, $84
	fm	$89, $61, $85
	fs	$88, $88, $89
	fm	$89, $60, $85
	fm	$2, $61, $84
	fa	$89, $89, $2
	fa	$60, $86, $88
	fa	$61, $87, $89
	a	$72, $79, $71
	shli	$73, $72, 3
	brsl	$0, store_cx
	fs	$60, $86, $88
	fs	$61, $87, $89
	a	$74, $72, $76
	shli	$73, $74, 3
	brsl	$0, store_cx
	ai	$71, $71, 1
	br	klp
inext:
	a	$79, $79, $75
	br	ilp
lennext:
	shli	$75, $75, 1
	br	lenloop
fftdone:
	bi	$92
	.section	.rodata
	.align	4
maskL:
	.byte	0,1,2,3,4,5,6,7,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f
maskR:
	.byte	0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0,1,2,3,4,5,6,7
	.section	.bss
	.align	7
buf:	.space	65536
tw:	.space	32768
