# T06 FFT, SPU assembly. One batch in LS, radix-2, twiddles from cosf/sinf.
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
	brsl	$0, make_tw
	il	$40, 0
	il	$65, 1
	il	$66, 2
	shli	$44, $4, 3
batch:
	ceq	$29, $40, $31
	brnz	$29, done
	a	$41, $32, $40
	mpy	$18, $41, $44
	or	$60, $10, $10
	or	$61, $11, $11
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	or	$43, $44, $44
	ilhu	$62, buf@h
	iohl	$62, buf@l
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	brsl	$0, fft_ls
	mpy	$18, $41, $44
	or	$60, $14, $14
	or	$61, $15, $15
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	or	$43, $44, $44
	ilhu	$62, buf@h
	iohl	$62, buf@l
	il	$63, 32
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	ai	$40, $40, 1
	br	batch
done:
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
make_tw:
	or	$90, $0, $0
	il	$70, 0
	rotmi	$71, $4, -1
twloop:
	ceq	$29, $70, $71
	brnz	$29, twdone
	or	$3, $70, $70
	brsl	$0, twiddle_pair
	ai	$70, $70, 1
	br	twloop
twdone:
	bi	$90
twiddle_pair:
	or	$91, $3, $3
	csflt	$50, $91, 0
	csflt	$51, $4, 0
	frest	$52, $51
	fi	$52, $51, $52
	ilhu	$53, 0xc0c9
	iohl	$53, 0x0fdb
	fm	$50, $50, $53
	fm	$50, $50, $52
	fm	$54, $50, $50
	ilhu	$53, 0x3f00
	iohl	$53, 0x0000
	fm	$55, $54, $53
	ilhu	$53, 0x3f80
	iohl	$53, 0x0000
	fs	$56, $53, $55
	ilhu	$53, 0x3e2a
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
	or	$3, $50, $50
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
	shli	$2, $91, 3
	ilhu	$58, tw@h
	iohl	$58, tw@l
	stqx	$56, $58, $2
	ai	$2, $2, 4
	stqx	$57, $58, $2
	bi	$0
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
	shli	$74, $71, 3
	lqx	$50, $58, $73
	rotqby	$50, $50, $73
	lqx	$51, $58, $74
	rotqby	$51, $51, $74
	rotqbyi	$64, $51, 4
	or	$51, $51, $64
	rotqbyi	$64, $50, 4
	or	$50, $50, $64
	stqx	$51, $58, $73
	stqx	$50, $58, $74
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
	il	$70, 0
ilp:
	clgt	$29, $4, $70
	brz	$29, lennext
	il	$71, 0
klp:
	clgt	$29, $76, $71
	brz	$29, inext
	mpy	$72, $71, $77
	shli	$73, $72, 3
	ilhu	$59, tw@h
	iohl	$59, tw@l
	lqx	$50, $59, $73
	rotqby	$50, $50, $73
	ai	$74, $73, 4
	lqx	$51, $59, $74
	rotqby	$51, $51, $74
	a	$72, $70, $71
	shli	$73, $72, 3
	a	$74, $72, $76
	shli	$2, $74, 3
	lqx	$52, $58, $73
	rotqby	$52, $52, $73
	lqx	$53, $58, $2
	rotqby	$53, $53, $2
	rotqbyi	$54, $53, 4
	fm	$55, $53, $50
	fm	$56, $54, $51
	fs	$55, $55, $56
	fm	$56, $53, $51
	fm	$57, $54, $50
	fa	$56, $56, $57
	rotqbyi	$57, $52, 4
	fa	$60, $52, $55
	fa	$61, $57, $56
	rotqbyi	$64, $61, 12
	or	$60, $60, $64
	fs	$62, $52, $55
	fs	$63, $57, $56
	rotqbyi	$64, $63, 12
	or	$62, $62, $64
	stqx	$60, $58, $73
	stqx	$62, $58, $2
	ai	$71, $71, 1
	br	klp
inext:
	a	$70, $70, $75
	br	ilp
lennext:
	shli	$75, $75, 1
	br	lenloop
fftdone:
	bi	$92
	.section	.bss
	.align	7
buf:	.space	65536
tw:	.space	32768
