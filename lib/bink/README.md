# Bink video codec

`video.cpp`, `video.h`, `frame.cpp`, `frame.h` are taken from OpenGothic
(https://github.com/Try/OpenGothic, `common/bink`, commit 972ba5b); only the notices at the top of the files were added.

As its README says, the implementation is based on the source code of the ffmpeg library (LGPL v2.1 or later).
The license of this folder is therefore the LGPL 2.1 or later ([COPYING.LGPLv2.1](COPYING.LGPLv2.1)), not the MIT license of the rest of the repository.
Copyright of the original: (c) 2007-2011 Peter Ross, (c) 2009 Daniel Verkamp, (c) 2009 Konstantin Shishkov.
The codec is a separate unit of this project and keeps that origin: changes to these files are to be shared
under the same terms.
