; ModuleID = 'xfawa_module'
source_filename = "xfawa_module"
target triple = "x86_64-pc-windows-msvc"

@xr_window_title_0 = private unnamed_addr constant [13 x i8] c"Smooth Morph\00", align 1
@xr_window_text_0_0 = private unnamed_addr constant [58 x i8] c"Smooth Morph | Primitive showcase with rotation animation\00", align 1

declare i32 @SetConsoleOutputCP(i32) local_unnamed_addr

declare i32 @SetConsoleCP(i32) local_unnamed_addr

declare i32 @xr_create_window(i32, i32, ptr) local_unnamed_addr

declare i32 @xr_show_window() local_unnamed_addr

declare i32 @xr_poll_events() local_unnamed_addr

declare i32 @xr_should_close() local_unnamed_addr

declare i32 @xr_begin_frame() local_unnamed_addr

declare i32 @xr_end_frame() local_unnamed_addr

declare i32 @xr_draw_text(i32, i32, ptr, i32) local_unnamed_addr

declare i32 @xr_set_clear_color(i32) local_unnamed_addr

declare i32 @xr_add_scene_object(i32, float, float, float, float, float, float, i32, float) local_unnamed_addr

declare i32 @xr_get_key(i32) local_unnamed_addr

declare i32 @xr_get_mouse_dx() local_unnamed_addr

declare i32 @xr_get_mouse_dy() local_unnamed_addr

declare void @xr_camera_create(float, float, float, float, float, float) local_unnamed_addr

declare void @xr_camera_move(i32, float) local_unnamed_addr

declare void @xr_camera_look(float, float) local_unnamed_addr

declare void @xr_set_loop_callback(ptr) local_unnamed_addr

define noundef i64 @main() local_unnamed_addr {
entry:
  %set_console_output_utf8 = tail call i32 @SetConsoleOutputCP(i32 65001)
  %set_console_utf8 = tail call i32 @SetConsoleCP(i32 65001)
  %0 = tail call i32 @xr_create_window(i32 800, i32 600, ptr nonnull @xr_window_title_0)
  %1 = tail call i32 @xr_set_clear_color(i32 16777215)
  %2 = tail call i32 @xr_show_window()
  tail call void @xr_camera_create(float 0.000000e+00, float 1.000000e+00, float 5.000000e+00, float 0.000000e+00, float 0.000000e+00, float 7.000000e+01)
  tail call void @xr_set_loop_callback(ptr nonnull @__loop_body_0)
  %xr_should_close1 = tail call i32 @xr_should_close()
  %xr_continue_loop2 = icmp eq i32 %xr_should_close1, 0
  br i1 %xr_continue_loop2, label %xr_loop_body_0, label %xr_loop_end_0

xr_loop_body_0:                                   ; preds = %entry, %xr_loop_body_0
  %3 = tail call i32 @xr_poll_events()
  %4 = tail call i32 @xr_begin_frame()
  %5 = tail call i32 @xr_draw_text(i32 10, i32 10, ptr nonnull @xr_window_text_0_0, i32 0)
  %6 = tail call i32 @xr_add_scene_object(i32 4, float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float 8.000000e+00, float 1.000000e+00, float 4.000000e+00, i32 1714730, float 0.000000e+00)
  %7 = tail call i32 @xr_add_scene_object(i32 2, float 0.000000e+00, float 5.000000e-01, float 0.000000e+00, float 0x3FF3333340000000, float 0x3FF3333340000000, float 0x3FF3333340000000, i32 16746564, float 0x3FD6571860000000)
  %8 = tail call i32 @xr_add_scene_object(i32 3, float 1.500000e+00, float 5.000000e-01, float 0.000000e+00, float 0x3FECCCCCC0000000, float 0x3FECCCCCC0000000, float 0x3FECCCCCC0000000, i32 4508927, float 0.000000e+00)
  %9 = tail call i32 @xr_add_scene_object(i32 8, float 0.000000e+00, float 1.000000e+00, float 0.000000e+00, float 1.000000e+00, float 0x3FC99999A0000000, float 1.000000e+00, i32 16729258, float 0x3FE921FB60000000)
  %10 = tail call i32 @xr_end_frame()
  %xr_should_close = tail call i32 @xr_should_close()
  %xr_continue_loop = icmp eq i32 %xr_should_close, 0
  br i1 %xr_continue_loop, label %xr_loop_body_0, label %xr_loop_end_0

xr_loop_end_0:                                    ; preds = %xr_loop_body_0, %entry
  ret i64 0
}

define internal void @__loop_body_0() {
entry:
  %keyboard.w = tail call i32 @xr_get_key(i32 87)
  %condcmp.not = icmp eq i32 %keyboard.w, 0
  br i1 %condcmp.not, label %ifcont, label %then

then:                                             ; preds = %entry
  tail call void @xr_camera_move(i32 0, float 0x3FB47AE140000000)
  br label %ifcont

ifcont:                                           ; preds = %then, %entry
  %keyboard.s = tail call i32 @xr_get_key(i32 83)
  %condcmp2.not = icmp eq i32 %keyboard.s, 0
  br i1 %condcmp2.not, label %ifcont4, label %then3

then3:                                            ; preds = %ifcont
  tail call void @xr_camera_move(i32 1, float 0x3FB47AE140000000)
  br label %ifcont4

ifcont4:                                          ; preds = %then3, %ifcont
  %keyboard.a = tail call i32 @xr_get_key(i32 65)
  %condcmp6.not = icmp eq i32 %keyboard.a, 0
  br i1 %condcmp6.not, label %ifcont8, label %then7

then7:                                            ; preds = %ifcont4
  tail call void @xr_camera_move(i32 2, float 0x3FB47AE140000000)
  br label %ifcont8

ifcont8:                                          ; preds = %then7, %ifcont4
  %keyboard.d = tail call i32 @xr_get_key(i32 68)
  %condcmp10.not = icmp eq i32 %keyboard.d, 0
  br i1 %condcmp10.not, label %ifcont12, label %then11

then11:                                           ; preds = %ifcont8
  tail call void @xr_camera_move(i32 3, float 0x3FB47AE140000000)
  br label %ifcont12

ifcont12:                                         ; preds = %then11, %ifcont8
  %mouse.dx = tail call i32 @xr_get_mouse_dx()
  %yaw.f = sitofp i32 %mouse.dx to float
  %mouse.dy = tail call i32 @xr_get_mouse_dy()
  %pitch.f = sitofp i32 %mouse.dy to float
  tail call void @xr_camera_look(float %yaw.f, float %pitch.f)
  ret void
}
