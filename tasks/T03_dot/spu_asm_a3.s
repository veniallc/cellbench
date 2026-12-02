# T03 f64 dot, SPU assembly. Two-lane accumulator.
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
	rotmi	$24, $4, -1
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
	shli	$7, $32, 1
	shli	$8, $31, 1
	ai	$18, $5, 1
	ceq	$29, $18, $6
	brz	$29, notail
	andi	$19, $4, 1
	a	$8, $8, $19
notail:
	shli	$18, $7, 3
	cg	$22, $11, $18
	a	$11, $11, $18
	a	$10, $10, $22
	cg	$22, $13, $18
	a	$13, $13, $18
	a	$12, $12, $22
	shli	$18, $5, 4
	cg	$22, $15, $18
	a	$15, $15, $18
	a	$14, $14, $22
	il	$40, 0
	il	$46, 0
	il	$48, 0
	il	$47, 0
chunk:
	sf	$41, $40, $8
	and	$41, $41, $16
	il	$42, 2
	clgt	$29, $42, $41
	and	$29, $29, $16
	brnz	$29, tail
	shli	$43, $41, 3
	il	$44, 8192
	clgt	$29, $43, $44
	and	$29, $29, $16
	brz	$29, chunksz
	il	$43, 8192
chunksz:
	andi	$43, $43, -16
	ilhu	$50, xbuf@h
	iohl	$50, xbuf@l
	or	$60, $10, $10
	or	$61, $11, $11
	or	$62, $50, $50
	il	$63, 64
	il	$65, 1
	il	$66, 2
	brsl	$0, dma_issue
	ilhu	$51, ybuf@h
	iohl	$51, ybuf@l
	or	$60, $12, $12
	or	$61, $13, $13
	or	$62, $51, $51
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	or	$55, $50, $50
	or	$56, $51, $51
	a	$58, $50, $43
vecloop:
	ai	$59, $55, 32
	clgt	$29, $58, $59
	and	$29, $29, $16
	brz	$29, vec1
	lqd	$71, 0($55)
	lqd	$72, 0($56)
	lqd	$74, 16($55)
	lqd	$75, 16($56)
	dfm	$73, $71, $72
	dfm	$76, $74, $75
	dfa	$46, $46, $73
	dfa	$46, $46, $76
	ai	$47, $47, 4
	ai	$55, $55, 32
	ai	$56, $56, 32
	br	vecloop
vec1:
	clgt	$29, $58, $55
	and	$29, $29, $16
	brz	$29, vecdone
	lqd	$71, 0($55)
	lqd	$72, 0($56)
	dfm	$73, $71, $72
	dfa	$46, $46, $73
	ai	$47, $47, 2
	ai	$55, $55, 16
	ai	$56, $56, 16
	br	vec1
vecdone:
	il	$44, 4096
	clgt	$29, $44, $47
	and	$29, $29, $16
	brnz	$29, nofold
	dfa	$48, $48, $46
	il	$46, 0
	il	$47, 0
nofold:
	clgt	$29, $58, $55
	and	$29, $29, $16
	brnz	$29, vecloop
	rotmi	$45, $43, -3
	a	$40, $40, $45
	cg	$22, $11, $43
	a	$11, $11, $43
	a	$10, $10, $22
	cg	$22, $13, $43
	a	$13, $13, $43
	a	$12, $12, $22
	br	chunk
tail:
	ceqi	$29, $41, 0
	and	$29, $29, $16
	brnz	$29, store
	il	$43, 16
	ilhu	$50, xbuf@h
	iohl	$50, xbuf@l
	or	$60, $10, $10
	or	$61, $11, $11
	or	$62, $50, $50
	il	$63, 64
	brsl	$0, dma_issue
	ilhu	$51, ybuf@h
	iohl	$51, ybuf@l
	or	$60, $12, $12
	or	$61, $13, $13
	or	$62, $51, $51
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	lqd	$71, 0($50)
	lqd	$72, 0($51)
	dfm	$73, $71, $72
	dfa	$46, $46, $73
store:
	dfa	$48, $48, $46
	rotqbyi	$72, $48, 8
	dfa	$48, $48, $72
	ilhu	$50, slot@h
	iohl	$50, slot@l
	stqd	$48, 0($50)
	or	$60, $14, $14
	or	$61, $15, $15
	or	$62, $50, $50
	il	$43, 16
	il	$63, 32
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	il	$3, 0
	bi	$80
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
	.section .bss
	.align	7
xbuf: .space 8192
ybuf: .space 8192
	.align	4
slot: .space 16
