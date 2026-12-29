# The Linux release package, kingpin-<version>-linux-x86_64.tar.gz; tools/linux/package.sh runs it.
# Steam Runtime 3 is Debian 11 (glibc 2.31) with GCC 14, so the programs run on distributions with glibc 2.31 or later.
FROM registry.gitlab.steamos.cloud/steamrt/sniper/sdk@sha256:ee829e4437aa6470b1c094ce52b99f4723ac4b32ccd0c8e13e8750a9949d728c AS build
ENV CC=gcc-14

ADD --checksum=sha256:5bb505d5e0cca0480a330f7f27ccf52c2b8b5214c5bba97df08899f5ef650c23 \
	https://github.com/Kitware/CMake/releases/download/v4.2.3/cmake-4.2.3-linux-x86_64.tar.gz /tmp/cmake.tar.gz
RUN tar -xzf /tmp/cmake.tar.gz -C /usr/local --strip-components=1

# The runtime's own SDL3 is linked against X11, Wayland and the sound servers, which a server does not have. SDL's
# default build loads them when it needs them.
ARG SDL3_VERSION=3.4.20
ADD --checksum=sha256:f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f \
	https://github.com/libsdl-org/SDL/releases/download/release-$SDL3_VERSION/SDL3-$SDL3_VERSION.tar.gz /tmp/sdl.tar.gz
RUN mkdir /tmp/sdl && tar -xzf /tmp/sdl.tar.gz -C /tmp/sdl --strip-components=1 \
	&& cmake -S /tmp/sdl -B /tmp/sdl/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/opt/sdl3 \
		-DCMAKE_INSTALL_LIBDIR=lib -DSDL_TEST_LIBRARY=OFF \
	&& cmake --build /tmp/sdl/build && cmake --install /tmp/sdl/build --strip

# libkpnp, built into the engine (KP_KPNP_DIR): the same tag as build.yml's KPNP_REF
ARG KPNP_REF=v0.4.0
ADD --checksum=sha256:83bcb1c468322f02fd8b94829e35bcf304a917fcb08edb453b0f957676498982 \
	https://github.com/kp-community/kp-network-protocol/archive/refs/tags/$KPNP_REF.tar.gz /tmp/kpnp.tar.gz
RUN mkdir /kpnp && tar -xzf /tmp/kpnp.tar.gz -C /kpnp --strip-components=1

COPY . /src
WORKDIR /src
ARG COMMIT
RUN : "${COMMIT:?}" && cmake --preset linux-gcc -DKP_KPNP_DIR=/kpnp -DCMAKE_C_COMPILER=$CC -DSDL3_ROOT=/opt/sdl3 \
		-DKP_BUILDID_OVERRIDE=$(echo $COMMIT | cut -c1-12) \
	&& cmake --build --preset linux-gcc && cmake --install build/linux-gcc --prefix /package

# the symbols beside the programs, as the PDBs in the Windows zip
RUN cd /package && for f in kingpin_kpc64 ref_kpc64.so; do \
		objcopy --only-keep-debug $f $f.debug && objcopy --strip-debug --add-gnu-debuglink=$f.debug $f && chmod -x $f.debug; \
	done

ARG SOURCE_URL
ARG SOURCE_DATE_EPOCH
RUN : "${SOURCE_URL:?}" "${SOURCE_DATE_EPOCH:?}" \
	&& sed 's/\r$//' README.md > /package/README.md && cp LICENSE CREDITS.md /package \
	&& cp ref_gl/CREDITS.md /package/ref_gl-CREDITS.md \
	&& cp /tmp/sdl/LICENSE.txt /package/SDL3-LICENSE.txt \
	&& version=$(sed -n 's/^#define KP_BUILD_RELEASE[^"]*"\(.*\)"/\1/p' build/linux-gcc/gen/kp_build.h) \
	&& printf '%s\n' "Community Kingpin $version: an engine for Kingpin: Life of Crime." \
		"Its source code is under the GNU General Public License, version 2 or later (see LICENSE)." \
		"The engine program includes WAMR, the WebAssembly Micro Runtime, under the Apache License 2.0 with the LLVM" \
		"exception (see WAMR-LICENSE.txt), so it is distributed under the GPL, version 3 (see COPYING.GPL3)." \
		"The renderer is distributed under version 2 or later." "" \
		"The complete corresponding source code of this release, the renderer included (ref_gl/), is available at:" \
		"$SOURCE_URL" "WAMR's source is part of it (thirdparty/wamr/)." "" \
		"libSDL3.so.0 is SDL $SDL3_VERSION (see SDL3-LICENSE.txt): https://github.com/libsdl-org/SDL" \
		"The engine program includes libkpnp $KPNP_REF, the Kingpin Network Protocol library: its implementation under the" \
		"GPL, version 2 or later, its interface headers under the MIT licence (in each header):" \
		"https://github.com/kp-community/kp-network-protocol/tree/$KPNP_REF" "" \
		> /package/SOURCE.txt \
	&& mkdir /out && cd /package && tar --sort=name --mtime=@$SOURCE_DATE_EPOCH --owner=0 --group=0 --numeric-owner -c * \
		| gzip -9n > /out/kingpin-$version-linux-x86_64.tar.gz

FROM scratch
COPY --from=build /out /
