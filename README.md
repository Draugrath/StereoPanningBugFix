# Stereo Panning Bug Fix

SKSE plugin for Skyrim Special Edition and Anniversary Edition. On stereo speakers and headphones, 3D sounds beside and
behind you are placed correctly (left or right), instead of leaking into both ears.

Source code: https://github.com/Draugrath/StereoPanningBugFix

## Headphone crossfeed (optional)

Off by default, for headphones only. With `bCrossfeed = true` in StereoPanningBugFix.ini, a sound fully on one side
also reaches the other ear, quieter and with less treble, as it does with a real head (Bauer crossfeed, as in bs2b).
`iCrossfeedPreset` sets how much reaches the other ear: 1 = most, 2 = medium, 3 = least. Leave it off for speakers.

bs2b (Bauer stereophonic-to-binaural, by Boris Mikhaylov) makes headphones sound closer to speakers and eases the
fatigue of fully separated left and right channels. It uses simple filters only: no HRTF, no room simulation.

## License

Stereo Panning Bug Fix
Copyright (C) 2026 Draugrath

This program is free software: you can redistribute it and/or modify it under the terms of the GNU General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with this program (LICENSE, or
StereoPanningBugFix-LICENSE.txt in the download). If not, see <https://www.gnu.org/licenses/>.

Additional permissions under GNU GPL version 3 section 7: see EXCEPTIONS.md (StereoPanningBugFix-EXCEPTIONS.txt in
the download).

## Third-party code

- CommonLibSSE-NG (https://github.com/alandtse/CommonLibSSE-NG): GPL-3.0-or-later with the Modding Exception and
  GPL-3.0 Linking Exception. Based on CommonLibSSE, Copyright (c) 2018 Ryan-rsm-McKenzie, MIT License.
- spdlog (https://github.com/gabime/spdlog): Copyright (c) 2016 Gabi Melman, MIT License.
- bs2b (https://bs2b.sourceforge.net): Copyright (c) 2005 Boris Mikhaylov, MIT License. The crossfeed formula and its
  three presets follow it.

The MIT License terms that apply to CommonLibSSE, spdlog and bs2b, with each copyright notice above:

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
