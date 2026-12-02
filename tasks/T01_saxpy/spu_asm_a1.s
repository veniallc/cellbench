# T01 asm attempt 1: double-buffered DMA, 4-wide software pipeline.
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
	lqd	$9, 192($3)
	shlqbyi	$9, $9, 8
	and	$9, $9, $16
	lqr	$17, splat_w0
	shufb	$9, $9, $9, $17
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
	cg	$22, $13, $18
	a	$13, $13, $18
	a	$12, $12, $22
	cg	$22, $15, $18
	a	$15, $15, $18
	a	$14, $14, $22
	il	$40, 0
	il	$39, 0
	sf	$41, $40, $8
	and	$41, $41, $16
	il	$42, 4
	clgt	$29, $42, $41
	and	$29, $29, $16
	brnz	$29, tail
	brsl	$0, chunk_bytes
	brsl	$0, load_bufs
	brsl	$0, issue_xy
	brsl	$0, wait_tag
mainloop:
	sf	$41, $40, $8
	and	$41, $41, $16
	shli	$36, $43, 0
	rotmi	$37, $43, -2
	a	$38, $40, $37
	sf	$41, $38, $8
	and	$41, $41, $16
	il	$42, 4
	clgt	$29, $41, $42
	and	$29, $29, $16
	brz	$29, no_prefetch
	or	$96, $10, $10
	or	$97, $11, $11
	or	$98, $12, $12
	or	$99, $13, $13
	or	$100, $43, $43
	cg	$22, $11, $43
	a	$11, $11, $43
	a	$10, $10, $22
	cg	$22, $13, $43
	a	$13, $13, $43
	a	$12, $12, $22
	xori	$39, $39, 1
	brsl	$0, chunk_bytes
	brsl	$0, load_bufs
	brsl	$0, issue_xy
	xori	$39, $39, 1
	or	$10, $96, $96
	or	$11, $97, $97
	or	$12, $98, $98
	or	$13, $99, $99
	or	$43, $100, $100
	brsl	$0, load_bufs
	br	did_prefetch
no_prefetch:
	brsl	$0, load_bufs
did_prefetch:
	brsl	$0, compute_cur
	il	$63, 32
	brsl	$0, issue_o
	sf	$41, $40, $8
	and	$41, $41, $16
	shli	$36, $43, 0
	rotmi	$37, $43, -2
	a	$40, $40, $37
	cg	$22, $11, $43
	a	$11, $11, $43
	a	$10, $10, $22
	cg	$22, $13, $43
	a	$13, $13, $43
	a	$12, $12, $22
	cg	$22, $15, $43
	a	$15, $15, $43
	a	$14, $14, $22
	sf	$41, $40, $8
	and	$41, $41, $16
	il	$42, 4
	clgt	$29, $41, $42
	and	$29, $29, $16
	brz	$29, drain
	xori	$39, $39, 1
	brsl	$0, load_bufs
	brsl	$0, wait_tag
	br	mainloop
drain:
	brsl	$0, wait_tag
	br	tail
chunk_bytes:
	shli	$43, $41, 2
	il	$44, 16384
	clgt	$29, $43, $44
	and	$29, $29, $16
	brz	$29, chunk_ok
	il	$43, 16384
chunk_ok:
	andi	$43, $43, -16
	bi	$0
load_bufs:
	ceqi	$29, $39, 0
	brz	$29, buf1
	ilhu	$50, x0@h
	iohl	$50, x0@l
	ilhu	$51, y0@h
	iohl	$51, y0@l
	ilhu	$52, o0@h
	iohl	$52, o0@l
	il	$65, 1
	il	$66, 2
	bi	$0
buf1:
	ilhu	$50, x1@h
	iohl	$50, x1@l
	ilhu	$51, y1@h
	iohl	$51, y1@l
	ilhu	$52, o1@h
	iohl	$52, o1@l
	il	$65, 2
	il	$66, 4
	bi	$0
issue_xy:
	or	$60, $10, $10
	or	$61, $11, $11
	or	$62, $50, $50
	il	$63, 64
	brsl	$0, dma_issue
	or	$60, $12, $12
	or	$61, $13, $13
	or	$62, $51, $51
	il	$63, 64
	br	dma_issue
issue_o:
	or	$60, $14, $14
	or	$61, $15, $15
	or	$62, $52, $52
	br	dma_issue
compute_cur:
	or	$55, $50, $50
	or	$56, $51, $51
	or	$57, $52, $52
	a	$58, $50, $43
c4:
	lqd	$71, 0($55)
	lqd	$72, 0($56)
	fma	$73, $9, $71, $72
	stqd	$73, 0($57)
	ai	$55, $55, 16
	ai	$56, $56, 16
	ai	$57, $57, 16
	clgt	$29, $58, $55
	and	$29, $29, $16
	brnz	$29, c4
	bi	$0
wait_tag:
	wrch	22, $66
	il	$64, 2
	wrch	23, $64
	rdch	$64, 24
	bi	$0
dma_issue:
	wrch	16, $62
	wrch	17, $60
	wrch	18, $61
	wrch	19, $43
	wrch	20, $65
	wrch	21, $63
	bi	$0
tail:
	sf	$41, $40, $8
	and	$41, $41, $16
	ceqi	$29, $41, 0
	and	$29, $29, $16
	brnz	$29, alldone
	il	$43, 16
	ilhu	$50, x0@h
	iohl	$50, x0@l
	or	$60, $10, $10
	or	$61, $11, $11
	or	$62, $50, $50
	il	$63, 64
	il	$65, 1
	il	$66, 2
	brsl	$0, dma_issue
	ilhu	$51, y0@h
	iohl	$51, y0@l
	or	$60, $12, $12
	or	$61, $13, $13
	or	$62, $51, $51
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, wait_tag
	lqd	$71, 0($50)
	lqd	$72, 0($51)
	fma	$73, $9, $71, $72
	stqd	$73, 0($50)
	or	$60, $14, $14
	or	$61, $15, $15
	or	$62, $50, $50
	il	$63, 32
	brsl	$0, dma_issue
	brsl	$0, wait_tag
alldone:
	il	$3, 0
	bi	$80

	.section .rodata
	.align	4
splat_w0:
	.byte	0,1,2,3,0,1,2,3,0,1,2,3,0,1,2,3
	.section .bss
	.align	7
x0: .space 16384
y0: .space 16384
o0: .space 16384
x1: .space 16384
y1: .space 16384
o1: .space 16384
