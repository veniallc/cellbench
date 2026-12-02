# T05 DGEMM, SPU assembly. 16-deep B panel, 2-wide dfm/dfa, k unrolled by 4.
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
	shlqbyi	$9, $7, 12
	and	$9, $9, $16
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
	ilhu	$17, dmask@h
	iohl	$17, dmask@l
	lqd	$17, 0($17)
	il	$65, 1
	il	$66, 2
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
	il	$40, 0
	shli	$44, $4, 3
rowloop:
	ceq	$29, $40, $31
	brnz	$29, done
	a	$41, $32, $40
	ilhu	$57, crow@h
	iohl	$57, crow@l
	or	$51, $57, $57
	shli	$36, $4, 3
zloop:
	ceqi	$29, $36, 0
	brnz	$29, zdone
	il	$46, 0
	stqd	$46, 0($51)
	ai	$51, $51, 16
	ai	$36, $36, -16
	br	zloop
zdone:
	il	$70, 0
panelloop:
	clgt	$29, $9, $70
	brz	$29, putrow
	sf	$71, $70, $9
	il	$72, 16
	clgt	$29, $71, $72
	brz	$29, kbok
	il	$71, 16
kbok:
	mpy	$18, $41, $9
	a	$18, $18, $70
	shli	$18, $18, 3
	or	$60, $10, $10
	or	$61, $11, $11
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	shli	$43, $71, 3
	ilhu	$62, apanel@h
	iohl	$62, apanel@l
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	mpy	$18, $70, $4
	shli	$18, $18, 3
	or	$60, $12, $12
	or	$61, $13, $13
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	mpy	$43, $71, $4
	shli	$43, $43, 3
	ilhu	$62, bpanel@h
	iohl	$62, bpanel@l
bchunk:
	ceqi	$29, $43, 0
	brnz	$29, compute
	il	$45, 16384
	clgt	$29, $43, $45
	brnz	$29, bbig
	or	$45, $43, $43
bbig:
	or	$73, $43, $43
	or	$43, $45, $45
	il	$63, 64
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	a	$62, $62, $45
	cg	$22, $61, $45
	a	$61, $61, $45
	a	$60, $60, $22
	sf	$43, $45, $73
	br	bchunk
compute:
	il	$35, 0
	ilhu	$55, apanel@h
	iohl	$55, apanel@l
jloop:
	clgt	$29, $4, $35
	brz	$29, panelnext
	shli	$36, $35, 3
	lqx	$46, $57, $36
	il	$37, 0
	ilhu	$58, bpanel@h
	iohl	$58, bpanel@l
tloop:
	ai	$39, $37, 4
	clgt	$29, $71, $39
	and	$29, $29, $16
	brz	$29, tleft
	shli	$38, $37, 3
	lqx	$74, $55, $38
	rotqby	$73, $74, $38
	and	$73, $73, $17
	rotqbyi	$75, $73, 8
	or	$73, $73, $75
	lqx	$72, $58, $36
	dfm	$75, $73, $72
	dfa	$46, $46, $75
	a	$58, $58, $44
	rotqbyi	$74, $74, 8
	and	$73, $74, $17
	rotqbyi	$75, $73, 8
	or	$73, $73, $75
	lqx	$72, $58, $36
	dfm	$75, $73, $72
	dfa	$46, $46, $75
	a	$58, $58, $44
	ai	$38, $38, 16
	lqx	$74, $55, $38
	rotqby	$73, $74, $38
	and	$73, $73, $17
	rotqbyi	$75, $73, 8
	or	$73, $73, $75
	lqx	$72, $58, $36
	dfm	$75, $73, $72
	dfa	$46, $46, $75
	a	$58, $58, $44
	rotqbyi	$74, $74, 8
	and	$73, $74, $17
	rotqbyi	$75, $73, 8
	or	$73, $73, $75
	lqx	$72, $58, $36
	dfm	$75, $73, $72
	dfa	$46, $46, $75
	a	$58, $58, $44
	ai	$37, $37, 4
	br	tloop
tleft:
	clgt	$29, $71, $37
	brz	$29, jstore
	shli	$38, $37, 3
	lqx	$73, $55, $38
	rotqby	$73, $73, $38
	and	$73, $73, $17
	rotqbyi	$75, $73, 8
	or	$73, $73, $75
	lqx	$72, $58, $36
	dfm	$75, $73, $72
	dfa	$46, $46, $75
	a	$58, $58, $44
	ai	$37, $37, 1
	br	tleft
jstore:
	stqx	$46, $57, $36
	ai	$35, $35, 2
	br	jloop
panelnext:
	a	$70, $70, $71
	br	panelloop
putrow:
	mpy	$18, $41, $4
	shli	$18, $18, 3
	or	$60, $14, $14
	or	$61, $15, $15
	cg	$22, $61, $18
	a	$61, $61, $18
	a	$60, $60, $22
	shli	$43, $4, 3
	ilhu	$62, crow@h
	iohl	$62, crow@l
	il	$63, 32
	brsl	$0, dma_issue
	brsl	$0, dma_wait
	ai	$40, $40, 1
	br	rowloop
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
	.section	.rodata
	.align	4
dmask:
	.int	-1, -1, 0, 0
	.section	.bss
	.align	7
apanel:
	.space	128
bpanel:
	.space	65536
crow:
	.space	4096
