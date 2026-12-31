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
	.globl	__real@40400000
	.section	.rdata,"dr",discard,__real@40400000
	.p2align	2, 0x0
__real@40400000:
	.long	0x40400000
	.globl	__real@40e00000
	.section	.rdata,"dr",discard,__real@40e00000
	.p2align	2, 0x0
__real@40e00000:
	.long	0x40e00000
	.globl	__real@bf000000
	.section	.rdata,"dr",discard,__real@bf000000
	.p2align	2, 0x0
__real@bf000000:
	.long	0xbf000000
	.globl	__real@40c00000
	.section	.rdata,"dr",discard,__real@40c00000
	.p2align	2, 0x0
__real@40c00000:
	.long	0x40c00000
	.text
	.globl	main
	.p2align	4
main:
.seh_proc main
	subq	$136, %rsp
	.seh_stackalloc 136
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
	movl	$800, %ecx
	movl	$600, %edx
	callq	xr_create_window
	movl	$16777215, %ecx
	callq	xr_set_clear_color
	callq	xr_show_window
	movl	$1115815936, 40(%rsp)
	movl	$1084227584, 32(%rsp)
	movss	__real@40400000(%rip), %xmm1
	movss	__real@40e00000(%rip), %xmm2
	xorps	%xmm0, %xmm0
	xorps	%xmm3, %xmm3
	callq	xr_camera_create
	leaq	__loop_body_0(%rip), %rcx
	callq	xr_set_loop_callback
	callq	xr_should_close
	testl	%eax, %eax
	jne	.LBB0_3
	movss	__real@bf000000(%rip), %xmm6
	movss	__real@40400000(%rip), %xmm7
	movss	__real@40c00000(%rip), %xmm8
	.p2align	4
.LBB0_2:
	callq	xr_poll_events
	callq	xr_begin_frame
	movl	$0, 64(%rsp)
	movl	$2241348, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm1, %xmm1
	xorps	%xmm3, %xmm3
	movl	$2, %ecx
	movaps	%xmm6, %xmm2
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$2241348, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm3, %xmm3
	movl	$2, %ecx
	movaps	%xmm7, %xmm1
	movaps	%xmm6, %xmm2
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$2241348, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm1, %xmm1
	movl	$2, %ecx
	movaps	%xmm6, %xmm2
	movaps	%xmm7, %xmm3
	callq	xr_add_scene_object
	movl	$0, 64(%rsp)
	movl	$2241348, 56(%rsp)
	movl	$1077936128, 48(%rsp)
	movl	$1077936128, 40(%rsp)
	movl	$1077936128, 32(%rsp)
	xorps	%xmm3, %xmm3
	movl	$2, %ecx
	movaps	%xmm8, %xmm1
	movaps	%xmm6, %xmm2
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
	.seh_startepilogue
	addq	$136, %rsp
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
	.asciz	"chk_iso"

	.globl	_fltused
