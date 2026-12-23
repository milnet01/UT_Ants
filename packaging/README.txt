UT Ants
=======

A new engine for Unreal Tournament (1999) maps. It takes the maps you
already own, rebuilds them with modern lighting and materials, and opens them
for you to explore. It is unfinished: there are no monsters or bots yet.

What you need
-------------

- Your own copy of Unreal Tournament, patched to version 469.
- A graphics card and driver with Vulkan 1.3.
- 64-bit Windows 10 (version 1903) or newer, or a 64-bit Linux from 2024 or
  newer (glibc 2.39, as in Ubuntu 24.04).

Starting it
-----------

Unpack the whole folder somewhere and keep its files together.

Windows: drag your Unreal Tournament folder onto ut-ants.exe. Or, in a
command prompt opened in this folder:

    ut-ants.exe "C:\UnrealTournament"

Linux, in a terminal opened in this folder:

    ./ut-ants "/path/to/UnrealTournament"

The Unreal Tournament folder is the one holding its System and Maps folders.
A list of your maps opens. Pick one: the first time, it is rebuilt before it
opens, which takes a while; after that it opens straight away. Escape closes
the map.

"ut-ants --help" lists the controls and every option.

More
----

Guide, source code and reporting a problem:
    https://github.com/milnet01/UT_Ants

UT Ants is free software under the GNU General Public License, version 3: see
LICENSE. The licences of the other projects' code inside it are in licenses.
The source this was built from is on that page, at the tag of this version.

We do not condone piracy. UT Ants includes none of Epic's content: it needs
your own copy of Unreal Tournament. Unreal Tournament is a trademark of Epic
Games. UT Ants is not affiliated with or endorsed by Epic Games.
