	.text
	.global	cb_kernel
	.type	cb_kernel, @function
cb_kernel:
	il	$4, 1
	wrch	28, $4
	il	$3, 0
	bi	$0
