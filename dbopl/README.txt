DBOPL, the OPL2/OPL3 emulator of DOSBox, by the DOSBox Team
(GPL version 2 or later, like msdos-player: see ../license/COPYING.txt).

dbopl.cpp and dbopl.h come from DOSBox Staging 0.75.0 (src/hardware),
commit 70999dcf88b46929e69a3bdc8c72989d0df86ea2, where the code is that of DOSBox
SVN with small portability fixes. Changes here: the DOSBox headers are
replaced by dbopl_types.h, and the Adlib::Handler wrapper by the C
functions in dbopl_api.h (at the end of dbopl.cpp).
