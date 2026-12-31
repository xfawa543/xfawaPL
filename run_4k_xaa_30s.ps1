$env:XFAWA_MESH='1'
$env:XFAWA_MESH_AA='xaa'
$env:XFAWA_MESH_RES='4'
$env:XFAWA_PROFILE_FRAME='1'
$env:XFAWA_DYN_FRAME='1'
$exe = (Resolve-Path ".\bin\auto_rotate2_test.exe").Path
cmd.exe /c "set XFAWA_MESH=1&& set XFAWA_MESH_AA=xaa&& set XFAWA_MESH_RES=4&& set XFAWA_PROFILE_FRAME=1&& set XFAWA_DYN_FRAME=1&& `"$exe`" > test_4k_xaa_dyn.log 2>&1"
