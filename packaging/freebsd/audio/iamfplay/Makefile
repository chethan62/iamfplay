# iamfplay - IAMF player for PipeWire
#
# STATUS: skeleton. It has never been built on FreeBSD. It needs
# audio/libiamf to build first (see that port's header).

PORTNAME=	iamfplay
DISTVERSION=	0.1.0
CATEGORIES=	audio
MASTER_SITES=	GH
DISTNAME=	iamfplay-${DISTVERSION}

MAINTAINER=	chethanda24@gmail.com
COMMENT=	IAMF immersive audio player for PipeWire
WWW=		https://github.com/chethan62/iamfplay

LICENSE=	BSD3CLAUSE
LICENSE_FILE=	${WRKSRC}/LICENSE

LIB_DEPENDS=	libpipewire-0.3.so:audio/pipewire \
		libiamf.so:audio/libiamf
RUN_DEPENDS=	ffmpeg:multimedia/ffmpeg

USES=		cmake pkgconfig python:run shebangfix
SHEBANG_FILES=	iamfgui.py

USE_GITHUB=	yes
GH_ACCOUNT=	chethan62
GH_TAGNAME=	2b2ae19e5985984c206d6c4b4d97ad065df753fe
# libiamf does not install its MP4 reader sources, so pull the tree for them.
GH_TUPLE=	AOMediaCodec:libiamf:v2.0.1:libiamf

CMAKE_ARGS=	-DIAMF_USE_SYSTEM=ON \
		-DMP4DIR=${WRKSRC_libiamf}/test/tools/iamfdec

PLIST_FILES=	bin/iamfplay \
		bin/mkiamf \
		bin/iamfgui \
		share/applications/iamfplay.desktop \
		share/icons/hicolor/scalable/apps/iamfplay.svg

do-install:
	${INSTALL_PROGRAM} ${WRKSRC}/build/iamfplay ${STAGEDIR}${PREFIX}/bin/iamfplay
	${INSTALL_SCRIPT} ${WRKSRC}/mkiamf ${STAGEDIR}${PREFIX}/bin/mkiamf
	${INSTALL_SCRIPT} ${WRKSRC}/iamfgui.py ${STAGEDIR}${PREFIX}/bin/iamfgui
	${INSTALL_DATA} ${WRKSRC}/desktop/iamfplay.desktop \
		${STAGEDIR}${PREFIX}/share/applications/iamfplay.desktop
	${INSTALL_DATA} ${WRKSRC}/desktop/iamfplay.svg \
		${STAGEDIR}${PREFIX}/share/icons/hicolor/scalable/apps/iamfplay.svg

.include <bsd.port.mk>
