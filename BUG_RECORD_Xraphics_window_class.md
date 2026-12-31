# Bug Record: Xraphics window class mismatch and logging changes

**Issue**: The window creation routine `xr_create_window` used a mismatched class name (`XfawaXraphicsWindow` registered vs a differently spelled name in the create call) and mixed ANSI/Unicode APIs (`GetModuleHandleA` / `RegisterClassA` with `CreateWindowExW`). This caused `CreateWindowExW` to fail (error 1400) and the fallback head‑less GL context was used, preventing the window from appearing.

**Symptoms**:
- `CreateWindowExW` returns `NULL`.
- Log file `init_log.txt` shows `CreateWindowExW failed – error 1400`.
- No visible window on a real desktop session.

**Resolution (fixed)**:
- Made class registration and window creation fully Unicode and consistent (`src/runtime/xfawa_winrt.cpp`):
  ```cpp
  g_instance = GetModuleHandleW(nullptr);
  WNDCLASSW wc{};
  wc.lpszClassName = L"XfawaXraphicsWindow";
  if (RegisterClassW(&wc) == 0) return false;
  // ...
  CreateWindowExW(0, L"XfawaXraphicsWindow", /* ... */);
  ```
- Corrected the spelling to **xraphics** (not xraphics) in the window class name and related MessageBox captions.
- Restored original window creation logic without extra `init_log.txt` writes.
- Removed additional file‑logging in `OpenGLBackend.cpp`.
- Set `xfawac.xfconf` to `xraphics_log=false`.

**Notes**: The issue has been recorded here. Future changes to window handling should keep the class name and character set consistent, and avoid unnecessary file logging unless explicitly required.
