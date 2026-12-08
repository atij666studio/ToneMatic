cue2ddp's own output for four discs, from the ddp-reverse-eng project
(https://github.com/ddp-reverse-eng/ddp-reverse-eng, MIT, see LICENSE):
exp/003, 005, 011 and 014 -- input.cue, run.args (the audio length in
sectors) and the DDPID, DDPMS, SD, CDTEXT.BIN and checksum files cue2ddp
wrote. `--batch ddp` writes the same discs with src/Ddp.cpp and compares
the records byte for byte.
