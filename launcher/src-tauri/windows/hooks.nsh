!macro NSIS_HOOK_PREINSTALL
  ClearErrors
  CreateDirectory "$INSTDIR"
  FileOpen $R9 "$INSTDIR\.htmod_write_test.tmp" w
  IfErrors _htmod_dir_not_writable
  FileClose $R9
  Delete "$INSTDIR\.htmod_write_test.tmp"
  Goto _htmod_dir_writable_ok

_htmod_dir_not_writable:
  IfSilent _htmod_dir_abort
  MessageBox MB_OK|MB_ICONEXCLAMATION "当前选择的安装目录需要管理员权限，无法以普通用户身份写入：$\r$\n$INSTDIR$\r$\n$\r$\n请改选普通可写目录（推荐使用默认路径或 D:\Games\YGOPro-HTmod）后重新安装，以保证安装及后续免弹窗自动更新正常生效。"
_htmod_dir_abort:
  Abort

_htmod_dir_writable_ok:
!macroend
