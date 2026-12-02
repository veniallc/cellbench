	.text
	.global	cb_kernel
	.type	cb_kernel, @function
cb_kernel:
	stop	0x2100
	il	$3, 0
	bi	$0
