# T02 sum in SPU assembly. Block-accumulates 4096 elements.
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
	lqd	$21, 96($3)
	and	$14, $21, $16
	shlqbyi	$15, $21, 4
	and	$15, $15, $16

	rotmi	$24, $4, -2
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
	shli	$7, $32, 2
	shli	$8, $31, 2
	ai	$18, $5, 1
	ceq	$29, $18, $6
	brz	$29, notail
	andi	$19, $4, 3
	a	$8, $8, $19
notail:
	shli	$18, $7, 2
	cg	$22, $11, $18
	a	$11, $11, $18
	a	$10, $10, $22
	shli	$18, $5, 4
	cg	$22, $15, $18
	a	$15, $15, $18
	a	$14, $14, $22

	il	$40, 0
	il	$46, 0
	il	$47, 0
	il	$48, 0
chunk:
	sf	$41, $40, $8
	and	$41, $41, $16
	il	$42, 4
	clgt	$29, $42, $41
	and	$29, $29, $16
	brnz	$29, tail
	shli	$43, $41, 2
	il	$44, 16384
	clgt	$29, $43, $44
	and	$29, $29, $16
	brz	$29, chunksz
	il	$43, 16384
chunksz:
	andi	$43, $43, -16
	ilhu	$50, xbuf@h
	iohl	$50, xbuf@l
	or	$60, $10, $10
	or	$61, $11, $11
	or	$62, $50, $50
	il	$63, 64
	brsl	$0, dma_go
	or	$55, $50, $50
	a	$58, $50, $43
vecloop:
	ai	$59, $55, 64
	clgt	$29, $58, $59
	and	$29, $29, $16
	brz	$29, vec1
	lqd	$71, 0($55)
	lqd	$74, 16($55)
	fa	$46, $46, $71
	lqd	$75, 32($55)
	fa	$46, $46, $74
	lqd	$76, 48($55)
	fa	$46, $46, $75
	fa	$46, $46, $76
	ai	$47, $47, 16
	ai	$55, $55, 64
	il	$44, 4096
	clgt	$29, $47, $44
	ceq	$30, $47, $44
	or	$29, $29, $30
	and	$29, $29, $16
	brz	$29, vecloop
	rotqbyi	$72, $46, 4
	fa	$73, $46, $72
	rotqbyi	$72, $73, 8
	fa	$73, $73, $72
	fa	$48, $48, $73
	il	$46, 0
	il	$47, 0
	br	vecloop
vec1:
	clgt	$29, $58, $55
	and	$29, $29, $16
	brz	$29, vecdone
	lqd	$71, 0($55)
	fa	$46, $46, $71
	ai	$47, $47, 4
	ai	$55, $55, 16
	il	$44, 4096
	clgt	$29, $44, $47
	and	$29, $29, $16
	brnz	$29, vec1
	rotqbyi	$72, $46, 4
	fa	$73, $46, $72
	rotqbyi	$72, $73, 8
	fa	$73, $73, $72
	fa	$48, $48, $73
	il	$46, 0
	il	$47, 0
	br	vec1
vecdone:
	clgt	$29, $58, $55
	and	$29, $29, $16
	brnz	$29, vecloop
	rotmi	$45, $43, -2
	a	$40, $40, $45
	cg	$22, $11, $43
	a	$11, $11, $43
	a	$10, $10, $22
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
	brsl	$0, dma_go
	lqd	$71, 0($50)
	fa	$46, $46, $71
store:
	rotqbyi	$72, $46, 4
	fa	$73, $46, $72
	rotqbyi	$72, $73, 8
	fa	$73, $73, $72
	fa	$48, $48, $73
	ilhu	$50, slot@h
	iohl	$50, slot@l
	stqd	$48, 0($50)
	or	$60, $14, $14
	or	$61, $15, $15
	or	$62, $50, $50
	il	$43, 16
	il	$63, 32
	brsl	$0, dma_go
	il	$3, 0
	bi	$80

dma_go:
	wrch	16, $62
	wrch	17, $60
	wrch	18, $61
	wrch	19, $43
	il	$64, 1
	wrch	20, $64
	wrch	21, $63
	il	$64, 2
	wrch	22, $64
	il	$64, 2
	wrch	23, $64
	rdch	$64, 24
	bi	$0

	.section .bss
	.align	7
xbuf:
	.space	16384
	.align	4
slot:
	.space	16
