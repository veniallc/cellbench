# T07 attempt 1. Scalar 3x3, chunked DMA, 16-byte aligned row stores.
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
	shlqbyi	$12, $20, 8
	and	$12, $12, $16
	shlqbyi	$13, $20, 12
	and	$13, $13, $16
	lqd	$21, 96($3)
	and	$14, $21, $16
	shlqbyi	$15, $21, 4
	and	$15, $15, $16
	ai	$8, $8, -2
	ai	$9, $4, -2
	ai	$44, $9, 3
	andi	$44, $44, -4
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
	il	$65, 1
	il	$66, 2
	or	$60, $12, $12
	or	$61, $13, $13
	il	$43, 48
	ilhu	$62, wts@h
	iohl	$62, wts@l
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	il	$40, 0
rowloop:
	ceq	$29, $40, $31
	brnz	$29, done
	a	$41, $32, $40
	il	$70, 0
rowget:
	ceqi	$29, $70, 3
	brnz	$29, compute
	a	$71, $41, $70
	shli	$18, $4, 2
	mpy	$18, $71, $18
	or	$60, $10, $10
	or	$61, $11, $11
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	shli	$43, $4, 2
	ilhu	$62, row0@h
	iohl	$62, row0@l
	shli	$72, $70, 13
	a	$62, $62, $72
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	ai	$70, $70, 1
	br	rowget
compute:
	il	$35, 0
jloop:
	clgt	$29, $9, $35
	brz	$29, putrow
	il	$46, 0
	il	$47, 0
	il	$48, 0
kloop:
	ceqi	$29, $48, 9
	brnz	$29, jstore
	shli	$73, $48, 2
	ilhu	$58, wts@h
	iohl	$58, wts@l
	lqx	$50, $58, $73
	rotqby	$50, $50, $73
	il	$75, 0
	il	$74, 3
	clgt	$29, $74, $48
	brnz	$29, dj_set
	il	$75, 1
	il	$74, 6
	clgt	$29, $74, $48
	brnz	$29, dj_set
	il	$75, 2
dj_set:
	shli	$76, $75, 1
	a	$76, $76, $75
	sf	$74, $76, $48
	a	$76, $35, $74
	shli	$73, $76, 2
	ilhu	$58, row0@h
	iohl	$58, row0@l
	shli	$72, $75, 13
	a	$58, $58, $72
	lqx	$51, $58, $73
	rotqby	$51, $51, $73
	fm	$52, $50, $51
	fa	$46, $46, $52
	ai	$48, $48, 1
	br	kloop
jstore:
	shli	$73, $35, 2
	ilhu	$58, outrow@h
	iohl	$58, outrow@l
	lqx	$67, $58, $73
	il	$64, -1
	andi	$68, $73, 15
	rotqby	$64, $64, $68
	rotqby	$46, $46, $68
	selb	$67, $67, $46, $64
	stqx	$67, $58, $73
	ai	$35, $35, 1
	br	jloop
putrow:
	shli	$18, $44, 2
	mpy	$18, $41, $18
	or	$60, $14, $14
	or	$61, $15, $15
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	shli	$43, $44, 2
	ilhu	$62, outrow@h
	iohl	$62, outrow@l
	il	$63, 32
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	ai	$40, $40, 1
	br	rowloop
done:
	il	$3, 0
	bi	$80
dma_chunk:
	or	$93, $0, $0
	or	$94, $62, $62
	or	$95, $60, $60
	or	$96, $61, $61
	or	$97, $43, $43
dloop:
	ceqi	$29, $97, 0
	brnz	$29, ddone
	il	$45, 16384
	clgt	$29, $97, $45
	brnz	$29, dbig
	or	$45, $97, $97
dbig:
	or	$43, $45, $45
	or	$62, $94, $94
	or	$60, $95, $95
	or	$61, $96, $96
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	a	$94, $94, $45
	cg	$22, $96, $45
	a	$96, $96, $45
	a	$95, $95, $22
	sf	$97, $45, $97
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
	.section	.rodata
	.align	4
maskL:
	.byte	0,1,2,3,4,5,6,7,0x18,0x19,0x1a,0x1b,0x1c,0x1d,0x1e,0x1f
maskR:
	.byte	0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,0,1,2,3,4,5,6,7
	.section	.bss
	.align	7
wts:	.space	256
row0:	.space	8192
row1:	.space	8192
row2:	.space	8192
outrow:	.space	8192
