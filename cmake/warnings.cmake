# Warning flags, shared by the engine and the renderer.
#
# kp_warnings(<target>): MSVC level 3 without the four warnings the Quake II code base trips over everywhere (implicit
# float / double / int narrowing, signed / unsigned compares, the CRT's "unsafe function" notices). The builds must
# stay free of warnings: fix the code rather than adding to this list.

function(kp_warnings target)
	if(MSVC)
		target_compile_options(${target} PRIVATE $<$<COMPILE_LANGUAGE:C,CXX>:/W3 /wd4244 /wd4305 /wd4018 /wd4996>)
	else()
		# GCC and Clang: set up with the portability work; nothing yet
	endif()
endfunction()
