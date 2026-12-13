# libiamf - reference IAMF decoder/renderer
#
# STATUS: skeleton. It has never been built on FreeBSD. The blocker is
# code/dep_codecs/CMakeLists.txt, which fetches opus, fdk-aac and flac from
# the network with ExternalProject at build time - ports policy forbids that,
# so it needs a patch to use the system libraries (see ../../README.md).

PORTNAME=	libiamf
DISTVERSION=	2.0.1
CATEGORIES=	audio
MASTER_SITES=	GH
DISTNAME=	libiamf-${DISTVERSION}

MAINTAINER=	chethanda24@gmail.com
COMMENT=	Reference decoder and renderer for IAMF immersive audio
WWW=		https://github.com/AOMediaCodec/libiamf

LICENSE=	BSD3CLAUSE
LICENSE_FILE=	${WRKSRC}/LICENSE

BUILD_DEPENDS=	eigen3>=3.4:math/eigen3
LIB_DEPENDS=	libopus.so:audio/opus \
		libFLAC.so:audio/flac \
		libfdk-aac.so:audio/fdk-aac

USES=		cmake pkgconfig

USE_GITHUB=	yes
GH_ACCOUNT=	AOMediaCodec
GH_PROJECT=	libiamf
GH_TAGNAME=	v2.0.1
# The oar renderer is a git submodule, so it is not in the release tarball.
# pffft is fetched from bitbucket upstream, which no longer serves anonymous
# git; the mirror at this commit still has pffft.c at the repo root.
GH_TUPLE=	AOMediaCodec:oar:${OAR_COMMIT}:oar \
		marton78:pffft:${PFFFT_COMMIT}:pffft

OAR_COMMIT=	a7a5cc890ee088e71ff6dc13628e6e7fe74a1481
PFFFT_COMMIT=	2a1958411fc6d1bae7b2a3e21b61fbba3bf3618e

CMAKE_ARGS=	-DENABLE_BUILD_CODECS=ON \
		-DUSE_SYSTEM_CODECS=ON \
		-DFETCHCONTENT_SOURCE_DIR_PFFFT=${WRKSRC_pffft} \
		-DCMAKE_C_FLAGS=-fno-semantic-interposition

post-patch:
	@${MV} ${WRKSRC_oar} ${WRKSRC}/code/dep_external/src/oar

.include <bsd.port.mk>
