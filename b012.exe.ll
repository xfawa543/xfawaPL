; ModuleID = 'xfawa_module'
source_filename = "xfawa_module"
target triple = "x86_64-pc-windows-msvc"

@str = private unnamed_addr constant [16 x i8] c"Button clicked!\00", align 1
@print_msgbox_title = private unnamed_addr constant [12 x i8] c"xfawa print\00", align 1
@xr_window_title_0 = private unnamed_addr constant [11 x i8] c"Print Demo\00", align 1
@xr_window_box_id_0_0 = private unnamed_addr constant [7 x i8] c"output\00", align 1
@xr_window_box_text_0_0 = private unnamed_addr constant [12 x i8] c"Output here\00", align 1
@xr_window_button_0_0 = private unnamed_addr constant [6 x i8] c"Print\00", align 1

declare i32 @SetConsoleOutputCP(i32) local_unnamed_addr

declare i32 @SetConsoleCP(i32) local_unnamed_addr

declare i32 @MessageBoxW(ptr, ptr, ptr, i32) local_unnamed_addr

declare i32 @MultiByteToWideChar(i32, i32, ptr, i32, ptr, i32) local_unnamed_addr

declare i32 @xr_create_window(i32, i32, ptr) local_unnamed_addr

declare i32 @xr_show_window() local_unnamed_addr

declare i32 @xr_poll_events() local_unnamed_addr

declare i32 @xr_should_close() local_unnamed_addr

declare i32 @xr_begin_frame() local_unnamed_addr

declare i32 @xr_end_frame() local_unnamed_addr

declare i32 @xr_draw_button(i32, i32, i32, i32, ptr, ptr) local_unnamed_addr

declare i32 @xr_draw_box(i32, i32, i32, i32, ptr, ptr) local_unnamed_addr

declare i32 @xr_append_box(ptr, ptr) local_unnamed_addr

declare i32 @xr_set_clear_color(i32) local_unnamed_addr

define noundef i64 @main() local_unnamed_addr {
entry:
  %set_console_output_utf8 = tail call i32 @SetConsoleOutputCP(i32 65001)
  %set_console_utf8 = tail call i32 @SetConsoleCP(i32 65001)
  %0 = tail call i32 @xr_create_window(i32 400, i32 300, ptr nonnull @xr_window_title_0)
  %1 = tail call i32 @xr_set_clear_color(i32 16777215)
  %2 = tail call i32 @xr_show_window()
  %xr_should_close1 = tail call i32 @xr_should_close()
  %xr_continue_loop2 = icmp eq i32 %xr_should_close1, 0
  br i1 %xr_continue_loop2, label %xr_loop_body_0, label %xr_loop_end_0

xr_loop_body_0:                                   ; preds = %entry, %xr_loop_body_0
  %3 = tail call i32 @xr_poll_events()
  %4 = tail call i32 @xr_begin_frame()
  %5 = tail call i32 @xr_draw_box(i32 50, i32 50, i32 300, i32 200, ptr nonnull @xr_window_box_id_0_0, ptr nonnull @xr_window_box_text_0_0)
  %6 = tail call i32 @xr_draw_button(i32 150, i32 260, i32 100, i32 30, ptr nonnull @xr_window_button_0_0, ptr nonnull @__xfawa_button_handler_0_1000)
  %7 = tail call i32 @xr_end_frame()
  %xr_should_close = tail call i32 @xr_should_close()
  %xr_continue_loop = icmp eq i32 %xr_should_close, 0
  br i1 %xr_continue_loop, label %xr_loop_body_0, label %xr_loop_end_0

xr_loop_end_0:                                    ; preds = %xr_loop_body_0, %entry
  ret i64 0
}

define internal void @__xfawa_button_handler_0_1000() {
entry:
  %append_box_result = tail call i32 @xr_append_box(ptr nonnull @xr_window_box_id_0_0, ptr nonnull @str)
  %append_box_ok.not = icmp eq i32 %append_box_result, 0
  br i1 %append_box_ok.not, label %append_box_fallback, label %append_box_continue

append_box_fallback:                              ; preds = %entry
  %wprint_buffer2 = alloca [256 x i16], align 2
  %wtitle_buffer3 = alloca [256 x i16], align 2
  %text_to_wide = call i32 @MultiByteToWideChar(i32 65001, i32 0, ptr nonnull @str, i32 -1, ptr nonnull %wprint_buffer2, i32 256)
  %title_to_wide = call i32 @MultiByteToWideChar(i32 65001, i32 0, ptr nonnull @print_msgbox_title, i32 -1, ptr nonnull %wtitle_buffer3, i32 256)
  %msgboxwcall = call i32 @MessageBoxW(ptr null, ptr nonnull %wprint_buffer2, ptr nonnull %wtitle_buffer3, i32 0)
  br label %append_box_continue

append_box_continue:                              ; preds = %entry, %append_box_fallback
  ret void
}
