.text
.global start
start:
	csrr	a0,mhartid
	addi	a0,a0,1
	slli	a0,a0,12
	la	a1,stacks
	add	sp,a0,a1
	j	machinemodestart
