FRAGMENTS 0.1.0 (build e91c514) for the PocketCHIP
https://github.com/Paco5687/fragments

On the PocketCHIP, in this folder:

    ./install.sh

It checks the programs, asks for sudo once and installs them under
/opt/fragments.  It does not change how the device boots, and it never touches
recordings, presets or settings.  docs/INSTALL.md explains every step,
docs/UPDATING.md how to update or go back, docs/MANUAL.md how to play.

The programs were compiled on a PocketCHIP (Debian 8 "jessie", armhf) and need
only libraries the tested image already has (install.sh checks).  The source for this exact build is
commit e91c514 of the repository above.  MIT licence (LICENSE); the embedded font
has its own (docs/THIRD-PARTY.md).
