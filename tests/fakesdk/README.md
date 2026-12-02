# Stand-in camera RAW SDKs

Premiercro's Blackmagic RAW and RED R3D bridges (`src/rawsdk_braw.cpp`,
`src/rawsdk_r3d.cpp`) build against the vendors' SDKs, which can't be put
in this repository. These stand-ins declare the same API, and only the parts
Premiercro uses, so the bridges can be built and tested without them. They
are laid out the way the real SDKs are:

- `braw/Include/BlackmagicRawAPI.h` and `BlackmagicRawAPIDispatch.cpp`: the
  dispatch dlopens `libBlackmagicRawAPI.so` (built from `braw/src`) and asks
  it for the factory, as Blackmagic's does.
- `r3d/Include/R3DSDK.h` and a static `Lib/linux64/libR3DSDKPIC-cpp11.a`
  that dlopens `REDR3D-x64.so` from the folder given to `InitializeSdk`, as
  RED's does.

Their "clips" are text files, `FAKEBRAW w h fps frames` or
`FAKER3D w h fps frames`, and each frame is a gradient whose red channel
counts frames. `bin/test-rawsdk` builds them and runs the bridge tests.
