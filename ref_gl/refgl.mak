# kp-refgl: the renderer DLL (ref_gl.dll) for Kingpin: Life of Crime, built with MSVC 14.x for x86.
#   build.cmd              (or: build.cmd clean)
# Prerequisites: see README.md (Build).

OUT  = build\ref_gl
OBJ  = $(OUT)\obj
SRC  = .

CFLAGS = /nologo /O2 /Oi /GL /GS- /MT /W3 /arch:SSE2 /fp:precise /D NDEBUG /D WIN32 /D _WINDOWS \
	/D _CRT_SECURE_NO_WARNINGS /D _CRT_NONSTDC_NO_DEPRECATE /wd4244 /wd4305 /wd4018 /wd4996
LFLAGS = /nologo /dll /LTCG /OPT:REF /OPT:ICF /machine:X86 /safeseh:no /def:$(SRC)\ref_gl.def
LIBS   = kernel32.lib user32.lib gdi32.lib winmm.lib advapi32.lib

OBJS = \
	$(OBJ)\gl_draw.obj $(OBJ)\gl_image.obj $(OBJ)\gl_light.obj $(OBJ)\gl_mesh.obj $(OBJ)\gl_model.obj \
	$(OBJ)\gl_rmain.obj $(OBJ)\gl_rmisc.obj $(OBJ)\gl_rsurf.obj $(OBJ)\gl_warp.obj $(OBJ)\glw_imp.obj \
	$(OBJ)\q_shared.obj $(OBJ)\q_shwin.obj $(OBJ)\qgl_win.obj $(OBJ)\gl_envmap.obj $(OBJ)\gl_sprfx.obj $(OBJ)\gl_part.obj $(OBJ)\gl_mlight.obj $(OBJ)\gl_refl.obj $(OBJ)\gl_lpaint.obj \
	$(OBJ)\gl_prof.obj $(OBJ)\gl_fx.obj $(OBJ)\gl_glstate.obj $(OBJ)\gl_fxtest.obj $(OBJ)\gl_mdigest.obj $(OBJ)\gl_imgdec.obj \
	$(OBJ)\gl_imgenc.obj $(OBJ)\gl_rmload.obj $(OBJ)\gl_rmgltf.obj $(OBJ)\gl_rmmd3.obj $(OBJ)\gl_rmskel.obj $(OBJ)\gl_rmanim.obj $(OBJ)\gl_rmprops.obj \
	$(OBJ)\gl_cgltf.obj $(OBJ)\gl_rmdraw.obj $(OBJ)\gl_rmgpu.obj $(OBJ)\gl_rworld.obj $(OBJ)\gl_rovl.obj $(OBJ)\gl_rdrip.obj \
	$(OBJ)\gl_post.obj $(OBJ)\gl_rmtest.obj $(OBJ)\gl_caps.obj $(OBJ)\gl_buffer.obj $(OBJ)\gl_program.obj $(OBJ)\gl_vstate.obj \
	$(OBJ)\gl_selftest.obj $(OBJ)\mikktspace.obj $(OBJ)\gl_logstats.obj $(OBJ)\gl_clarity.obj

ref_gl: dirs $(OUT)\ref_gl.dll

dirs:
	@if not exist $(OBJ) mkdir $(OBJ)

$(OUT)\ref_gl.dll: $(OBJS) $(OBJ)\ref_gl.res $(SRC)\ref_gl.def
	link $(LFLAGS) /map:$(OUT)\ref_gl.map /out:$@ $(OBJS) $(OBJ)\ref_gl.res $(LIBS)

# the version resource (product name, version, licence)
$(OBJ)\ref_gl.res: $(SRC)\ref_gl.rc $(SRC)\ref_version.h
	rc /nologo /i $(SRC) /fo $@ $(SRC)\ref_gl.rc

# every object is rebuilt when any header changes (the sources share most headers and the build is small)
HEADERS = $(SRC)\*.h ..\qcommon\*.h
$(OBJS): $(HEADERS)

{$(SRC)}.c{$(OBJ)}.obj::
	cl $(CFLAGS) /Fo$(OBJ)\ /c $<

{$(SRC)}.cpp{$(OBJ)}.obj::
	cl $(CFLAGS) /EHsc /Fo$(OBJ)\ /c $<

clean:
	@if exist build rmdir /s /q build
