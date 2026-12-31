@echo off
set XFAWA_MESH=1
set XFAWA_WINDOW=2560x1440
set XFAWA_MESH_RES=2
set XFAWA_PRESENT_FILTER=linear
set XFAWA_NO_VSYNC=1
set XFAWA_SAVE_FRAME=5
set XFAWA_SAVE_TAG=%1
set XFAWA_MESH_AA=%1
cd /d C:\Users\Administrator\Desktop\xfawaPL
start /wait bin\scene_cube_gallery.exe
