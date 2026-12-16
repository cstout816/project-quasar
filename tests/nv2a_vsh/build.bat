@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set K=..\..\local-tools\xboxrecomp\src\kernel
cl /nologo /std:c11 /O2 /fp:precise /I%K% %K%\nv2a_vsh_interp.c nv2a_vsh_batch_test.c /Fe:vsh_batch_test.exe
