# Updating FRAGMENTS

An update installs a new release next to the old one and switches to it. The
release it replaces is kept, so one command goes back. Recordings, presets and
settings are never touched by an update, a rollback or an uninstall.

Leave the instrument with **ESC** before you update: compiling, and the
self-test, compete with it for the PocketCHIP's single processor core.

## Which release is installed?

```bash
fragments --version
```

```bash
sudo /opt/fragments/bin/fragments-appliance status
```

The second also shows the release kept for going back, how the device boots,
and whether anything is out of place. Releases and what changed in each are
listed on the [releases page](https://github.com/Paco5687/fragments/releases)
and in the [changelog](../CHANGELOG.md).

## Updating from a release package

Exactly like the first install ([INSTALL.md](INSTALL.md#1-a-release-package)):
download the new package, unpack it, run its `install.sh`.

```bash
curl -L -o fragments-pocketchip.tar.gz https://github.com/Paco5687/fragments/releases/latest/download/fragments-pocketchip.tar.gz
```

```bash
tar xzf fragments-pocketchip.tar.gz
```

Each package unpacks into a folder named after its version and build, so pick
the new one:

```bash
ls -d fragments-*-pocketchip
```

```bash
cd fragments-<version>-<build>-pocketchip && ./install.sh
```

Folders of older packages can be deleted; nothing installed lives in them.

## Updating a copy of the source

```bash
cd fragments && git pull && ./install.sh
```

`install.sh` recompiles what changed, tests the build and installs it.

Without `git`: remove the old folder (`rm -rf fragments-main`), then download,
unpack and run `./install.sh` again as in
[INSTALL.md](INSTALL.md#2-from-the-source-on-the-device).

## Updating with a development server

```bash
git pull
```

```bash
scripts/build.sh && scripts/test.sh
```

```bash
scripts/deploy.sh
```

## Going back

```bash
sudo /opt/fragments/bin/fragments-appliance rollback
```

This switches to the previous release; run it again to return to the newer
one. The installer keeps the four newest releases in
`/opt/fragments/releases`.

An older release reads the settings a newer one saved as well as it can: what
it does not know (an engine or an effects page added since) falls back to
something it does, and once it saves the settings they are in its own format.
Presets in slots the older release does not have are not shown by it, but
their files stay.

## After an update

- If the PocketCHIP boots into FRAGMENTS, it now boots into the new release:
  nothing else has to be done.
- If an update should ever leave the device at a terminal instead of the
  instrument, `fragments` there starts it by hand, and the rollback above
  returns to the release that worked. [BOOT.md](BOOT.md#recovery) lists the
  other ways out.
- New releases can add settings; your saved ones are kept and the new ones
  start at their defaults.
