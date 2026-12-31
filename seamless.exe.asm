	.def	@feat.00;
	.scl	3;
	.type	0;
	.endef
	.globl	@feat.00
@feat.00 = 0
	.file	"xfawa_module"
	.def	main;
	.scl	2;
	.type	32;
	.endef
	.globl	__real@40c00000
	.section	.rdata,"dr",discard,__real@40c00000
	.p2align	2, 0x0
__real@40c00000:
	.long	0x40c00000
	.globl	__real@40800000
	.section	.rdata,"dr",discard,__real@40800000
	.p2align	2, 0x0
__real@40800000:
	.long	0x40800000
	.globl	__real@41100000
	.section	.rdata,"dr",discard,__real@41100000
	.p2align	2, 0x0
__real@41100000:
	.long	0x41100000
	.globl	__real@bfc00000
	.section	.rdata,"dr",discard,__real@bfc00000
	.p2align	2, 0x0
__real@bfc00000:
	.long	0xbfc00000
	.globl	__real@40400000
	.section	.rdata,"dr",discard,__real@40400000
	.p2align	2, 0x0
__real@40400000:
	.long	0x40400000
	.globl	__real@3fc00000
	.section	.rdata,"dr",discard,__real@3fc00000
	.p2align	2, 0x0
__real@3fc00000:
	.long	0x3fc00000
	.globl	__real@3f000000
	.section	.rdata,"dr",discard,__real@3f000000
	.p2align	2, 0x0
__real@3f000000:
	.long	0x3f000000
	.globl	__real@40000000
	.section	.rdata,"dr",discard,__real@40000000
	.p2align	2, 0x0
__real@40000000:
	.long	0x40000000
	.globl	__real@40900000
	.section	.rdata,"dr",discard,__real@40900000
	.p2align	2, 0x0
__real@40900000:
	.long	0x40900000
	.globl	__real@be800000
	.section	.rdata,"dr",discard,__real@be800000
	.p2align	2, 0x0
__real@be800000:
	.long	0xbe800000
	.globl	__real@40c80000
	.section	.rdata,"dr",discard,__real@40c80000
	.p2align	2, 0x0
__real@40c80000:
	.long	0x40c80000
	.text
	.globl	main
	.p2align	4
main:
.seh_proc main
	pushq	%rsi
	.seh_pushreg %rsi
	subq	$240, %rsp
	.seh_stackalloc 240
	movaps	%xmm15, 224(%rsp)
	.seh_savexmm %xmm15, 224
	movaps	%xmm14, 208(%rsp)
	.seh_savexmm %xmm14, 208
	movaps	%xmm13, 192(%rsp)
	.seh_savexmm %xmm13, 192
	movaps	%xmm12, 176(%rsp)
	.seh_savexmm %xmm12, 176
	movaps	%xmm11, 160(%rsp)
	.seh_savexmm %xmm11, 160
	movaps	%xmm10, 144(%rsp)
	.seh_savexmm %xmm10, 144
	movaps	%xmm9, 128(%rsp)
	.seh_savexmm %xmm9, 128
	movaps	%xmm8, 112(%rsp)
	.seh_savexmm %xmm8, 112
	movaps	%xmm7, 96(%rsp)
	.seh_savexmm %xmm7, 96
	movaps	%xmm6, 80(%rsp)
	.seh_savexmm %xmm6, 80
	.seh_endprologue
	movl	$65001, %ecx
	callq	SetConsoleOutputCP
	movl	$65001, %ecx
	callq	SetConsoleCP
	movl	$1, %ecx
	callq	xr_set_xraphics_log
	leaq	.Lxr_window_title_0(%rip), %r8
	movl	$900, %ecx
	movl	$600, %edx
	callq	xr_create_window
	movl	$16777215, %ecx
	callq	xr_set_clear_color
	callq	xr_show_window
	movl	$1115815936, 40(%rsp)
	movl	$1090519040, 32(%rsp)
	movss	__real@40c00000(%rip), %xmm0
	movss	__real@40800000(%rip), %xmm1
	movss	__real@41100000(%rip), %xmm2
	xorps	%xmm3, %xmm3
	callq	xr_camera_create
	leaq	__loop_body_0(%rip), %rcx
	callq	xr_set_loop_callback
	callq	xr_should_close
	testl	%eax, %eax
	jne	.LBB0_3
	leaq	.Lxr_window_text_0_0(%rip), %rsi
	movss	__real@bfc00000(%rip), %xmm6
	movss	__real@40400000(%rip), %xmm7
	movss	__real@40c00000(%rip), %xmm8
	movss	__real@3fc00000(%rip), %xmm9
	movss	__real@3f000000(%rip), %xmm10
	movss	__real@40800000(%rip), %xmm11
	movss	__real@40000000(%rip), %xmm12
	movss	__real@40900000(%rip), %xmm13
	movss	__real@be800000(%rip), %xmm14
	movss	__real@40c80000(%rip), %xmm15
	.p2align	4
.LBB0_2:
	callq	xr_poll_events
	callq	xr_begin_frame
	movl	$10, %ecx
	movl	$10, %edx
	movq	%rsi, %r8
	xorl	%r9d, %r9d
	callq	xr_draw_text
	movl	$0, 64(%rsp)
	movl	$6715272, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm1, %xmm1
	xorps	%xmm3, %xmm3
	movl	$2, %ecx
	movaps	%xmm6, %xmm2
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$6715272, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm3, %xmm3
	movl	$2, %ecx
	movaps	%xmm7, %xmm1
	movaps	%xmm6, %xmm2
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$6715272, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm3, %xmm3
	movl	$2, %ecx
	movaps	%xmm8, %xmm1
	movaps	%xmm6, %xmm2
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$11176021, 56(%rsp)
	movl	$1065353216, 48(%rsp)
	movl	$1073741824, 40(%rsp)
	movl	$1065353216, 32(%rsp)
	movl	$2, %ecx
	movaps	%xmm9, %xmm1
	movaps	%xmm10, %xmm2
	movaps	%xmm11, %xmm3
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$11176021, 56(%rsp)
	movl	$1065353216, 48(%rsp)
	movl	$1065353216, 40(%rsp)
	movl	$1065353216, 32(%rsp)
	movl	$2, %ecx
	movaps	%xmm9, %xmm1
	movaps	%xmm12, %xmm2
	movaps	%xmm11, %xmm3
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$5614182, 56(%rsp)
	movl	$1056964608, 48(%rsp)
	movl	$1056964608, 40(%rsp)
	movl	$1082130432, 32(%rsp)
	movl	$2, %ecx
	movaps	%xmm13, %xmm1
	movaps	%xmm14, %xmm2
	movaps	%xmm11, %xmm3
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$5614182, 56(%rsp)
	movl	$1056964608, 48(%rsp)
	movl	$1056964608, 40(%rsp)
	movl	$1082130432, 32(%rsp)
	movl	$2, %ecx
	movaps	%xmm13, %xmm1
	movaps	%xmm14, %xmm2
	movaps	%xmm15, %xmm3
	callq	xr_add_scene_object
	callq	xr_end_frame
	callq	xr_should_close
	testl	%eax, %eax
	je	.LBB0_2
.LBB0_3:
	xorl	%eax, %eax
	movaps	80(%rsp), %xmm6
	movaps	96(%rsp), %xmm7
	movaps	112(%rsp), %xmm8
	movaps	128(%rsp), %xmm9
	movaps	144(%rsp), %xmm10
	movaps	160(%rsp), %xmm11
	movaps	176(%rsp), %xmm12
	movaps	192(%rsp), %xmm13
	movaps	208(%rsp), %xmm14
	movaps	224(%rsp), %xmm15
	.seh_startepilogue
	addq	$240, %rsp
	popq	%rsi
	.seh_endepilogue
	retq
	.seh_endproc

	.def	__loop_body_0;
	.scl	3;
	.type	32;
	.endef
	.globl	__real@3dcccccd
	.section	.rdata,"dr",discard,__real@3dcccccd
	.p2align	2, 0x0
__real@3dcccccd:
	.long	0x3dcccccd
	.text
	.p2align	4
__loop_body_0:
.seh_proc __loop_body_0
	subq	$56, %rsp
	.seh_stackalloc 56
	movaps	%xmm6, 32(%rsp)
	.seh_savexmm %xmm6, 32
	.seh_endprologue
	movl	$87, %ecx
	callq	xr_get_key
	testl	%eax, %eax
	je	.LBB1_2
	movss	__real@3dcccccd(%rip), %xmm1
	xorl	%ecx, %ecx
	callq	xr_camera_move
.LBB1_2:
	movl	$83, %ecx
	callq	xr_get_key
	testl	%eax, %eax
	je	.LBB1_4
	movss	__real@3dcccccd(%rip), %xmm1
	movl	$1, %ecx
	callq	xr_camera_move
.LBB1_4:
	movl	$65, %ecx
	callq	xr_get_key
	testl	%eax, %eax
	je	.LBB1_6
	movss	__real@3dcccccd(%rip), %xmm1
	movl	$2, %ecx
	callq	xr_camera_move
.LBB1_6:
	movl	$68, %ecx
	callq	xr_get_key
	testl	%eax, %eax
	je	.LBB1_8
	movss	__real@3dcccccd(%rip), %xmm1
	movl	$3, %ecx
	callq	xr_camera_move
.LBB1_8:
	movl	$32, %ecx
	callq	xr_get_key
	testl	%eax, %eax
	je	.LBB1_10
	movss	__real@3dcccccd(%rip), %xmm1
	movl	$4, %ecx
	callq	xr_camera_move
.LBB1_10:
	movl	$17, %ecx
	callq	xr_get_key
	testl	%eax, %eax
	je	.LBB1_12
	movss	__real@3dcccccd(%rip), %xmm1
	movl	$5, %ecx
	callq	xr_camera_move
.LBB1_12:
	callq	xr_get_mouse_dx
	xorps	%xmm6, %xmm6
	cvtsi2ss	%eax, %xmm6
	callq	xr_get_mouse_dy
	xorps	%xmm1, %xmm1
	cvtsi2ss	%eax, %xmm1
	movaps	%xmm6, %xmm0
	movaps	32(%rsp), %xmm6
	.seh_startepilogue
	addq	$56, %rsp
	.seh_endepilogue
	jmp	xr_camera_look
	.seh_endproc

	.section	.rdata,"dr"
.Lxr_window_title_0:
	.asciz	"\346\227\240\347\274\235\350\264\264\345\220\210\347\244\272\344\276\213 / Seamless Union Demo (gap=0)"

.Lxr_window_text_0_0:
	.asciz	"\346\211\200\346\234\211\347\233\270\351\202\273\351\235\242\351\227\264\350\267\235 = 0\357\274\210\346\227\240\347\274\235\346\213\274\346\216\245\357\274\214\346\227\240\351\234\200\351\207\215\345\217\240\357\274\211"

	.globl	_fltused
