#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

"""Export selected single-wave sounds from an already extracted NintendoWare archive."""

import argparse
import hashlib
import json
import struct
import wave
from pathlib import Path


class NintendoWare:
    """Resolve relative references within a little-endian NintendoWare container."""

    def __init__(self, data, magic):
        self.data = data
        # Stored group sizes may exclude the final alignment padding.
        if data[:6] != magic + b"\xff\xfe" or abs(self.u32(12) - len(data)) >= 64:
            raise ValueError(f"invalid {magic.decode()} header")
        self.blocks = {}
        for index in range(self.u16(16)):
            kind, offset, size = struct.unpack_from("<H2xII", data, 20 + index * 12)
            if offset < 20 or size < 8 or offset >= len(data) or offset + size > self.u32(12):
                raise ValueError("invalid block bounds")
            self.blocks[kind] = (offset + 8, min(offset + size, len(data)))

    def u16(self, offset):
        return struct.unpack_from("<H", self.data, offset)[0]

    def u32(self, offset):
        return struct.unpack_from("<I", self.data, offset)[0]

    def ref(self, offset, base):
        relative = self.u32(offset + 4)
        if relative == 0xFFFFFFFF or not 0 <= base + relative < len(self.data):
            raise ValueError("missing or invalid reference")
        return base + relative

    def entry(self, table, index):
        if not 0 <= index < self.u32(table):
            raise ValueError("index outside reference table")
        return self.ref(table + 4 + 8 * index, table)

    def entries(self, table):
        count = self.u32(table)
        if table + 4 + count * 8 > len(self.data):
            raise ValueError("reference table exceeds file bounds")
        return (self.entry(table, index) for index in range(count))

    def block_file(self, offset, size, block):
        start, end = self.blocks[block]
        if size <= 0 or start + offset + size > end:
            raise ValueError("subfile exceeds its block bounds")
        return self.data[start + offset:start + offset + size]


class SoundArchive(NintendoWare):
    def __init__(self, data):
        super().__init__(data, b"FSAR")
        info = self.blocks[0x2001][0]
        self.sound_table = self.ref(info, info)
        self.wave_archives = self.ref(info + 0x18, info)
        group_table = self.ref(info + 0x20, info)
        file_table = self.ref(info + 0x30, info)
        strings = self.blocks[0x2000][0]
        self.strings = self.ref(strings, strings)
        self.files = {}
        for file_id, entry in enumerate(self.entries(file_table)):
            if self.u16(entry) != 0x220C:
                continue
            internal = self.ref(entry, entry)
            offset, size = struct.unpack_from("<II", data, internal + 4)
            if offset != 0xFFFFFFFF and size != 0xFFFFFFFF:
                self.files[file_id] = self.block_file(offset, size, 0x2002)
        for entry in self.entries(group_table):
            group_id = self.u32(entry)
            if group_id not in self.files:
                continue
            group = NintendoWare(self.files[group_id], b"FGRP")
            for location in group.entries(group.blocks[0x7800][0]):
                file_id, offset, size = struct.unpack_from("<I4xII", group.data, location)
                if offset != 0xFFFFFFFF and size not in (0, 0xFFFFFFFF):
                    self.files.setdefault(file_id, group.block_file(offset, size, 0x7801))

    def sounds(self):
        for index, entry in enumerate(self.entries(self.sound_table)):
            if not self.u32(entry + 20) & 1:
                continue
            string_id = self.u32(entry + 24)
            if string_id >= self.u32(self.strings):
                raise ValueError("sound name outside string table")
            string_ref = self.strings + 4 + string_id * 12
            start = self.ref(string_ref, self.strings)
            end = start + self.u32(string_ref + 8)
            name = self.data[start:end].rstrip(b"\0").decode("utf-8")
            yield name, index, entry

    def wave_for_sound(self, index, entry):
        if self.u16(entry + 12) != 0x2202:
            raise ValueError("sound uses a sequence or stream")
        file_id = self.u32(entry)
        wsd_index = self.u32(self.ref(entry + 12, entry))
        wsd = NintendoWare(self.files[file_id], b"FWSD")
        info = wsd.blocks[0x6800][0]
        wave_ids = wsd.ref(info, info)
        sound_data = wsd.entry(wsd.ref(info + 8, info), wsd_index)
        tracks = wsd.ref(sound_data + 8, sound_data)
        notes = wsd.ref(sound_data + 16, sound_data)
        events = [event for track in wsd.entries(tracks)
                  for event in wsd.entries(wsd.ref(track, track))]
        if len(events) != 1 or wsd.u32(events[0]) != 0:
            raise ValueError("sound requires timed or layered playback")
        note = wsd.entry(notes, wsd.u32(events[0] + 8))
        wave_id = wsd.u32(note)
        if wave_id >= wsd.u32(wave_ids):
            raise ValueError("invalid wave id")
        archive_id, wave_index = struct.unpack_from("<II", wsd.data, wave_ids + 4 + wave_id * 8)
        if archive_id >> 24 != 5:
            raise ValueError("invalid wave archive item type")
        archive_file = self.u32(self.entry(self.wave_archives, archive_id & 0xFFFFFF))
        war = NintendoWare(self.files[archive_file], b"FWAR")
        wave_table = war.blocks[0x6800][0]
        if wave_index >= war.u32(wave_table):
            raise ValueError("wave index outside archive")
        offset, size = struct.unpack_from("<II", war.data, wave_table + 8 + 12 * wave_index)
        wave_data = war.block_file(offset, size, 0x6801)
        sound_info = wsd.ref(sound_data, sound_data)
        pitch = optional_float(wsd, sound_info, 0x02)
        pitch *= optional_float(wsd, note + 4, 0x08)
        archive_volume = self.data[entry + 8]
        note_flags = wsd.u32(note + 4)
        note_volume = wsd.u32(note + 8 + 4 * (note_flags & 1)) if note_flags & 2 else 127
        return wave_data, {
            "sound_id": index, "file_id": file_id, "wsd_index": wsd_index,
            "wave_archive_file_id": archive_file, "wave_index": wave_index,
            "volume": round(archive_volume * note_volume / 127), "pitch": pitch,
        }


def optional_float(container, flags_offset, flag):
    flags = container.u32(flags_offset)
    if flags & flag:
        offset = flags_offset + 4 + 4 * (flags & (flag - 1)).bit_count()
        return struct.unpack_from("<f", container.data, offset)[0]
    return 1.0


def decode_dsp(data, start, frames, coefficients, history):
    """Decode Nintendo DSP ADPCM frames using the channel's initial predictor history."""
    first, second = history
    remaining = frames
    for offset in range(start, start + ((frames + 13) // 14) * 8, 8):
        frame = data[offset:offset + 8]
        if len(frame) != 8 or frame[0] >> 4 > 7:
            raise ValueError("invalid DSP ADPCM frame")
        predictor = (frame[0] >> 4) * 2
        scale = 1 << (frame[0] & 15)
        for index in range(min(remaining, 14)):
            encoded = frame[1 + index // 2]
            signed = (encoded & 15 if index & 1 else encoded >> 4)
            if signed >= 8:
                signed -= 16
            predicted = coefficients[predictor] * first + coefficients[predictor + 1] * second
            sample = ((signed * scale << 11) + predicted + 1024) >> 11
            first, second = max(-32768, min(32767, sample)), first
            yield first
        remaining -= 14


def decode_wave(data):
    wav = NintendoWare(data, b"FWAV")
    info = wav.blocks[0x7000][0]
    data_start, data_end = wav.blocks[0x7001]
    codec = data[info]
    rate, frames, channels = wav.u32(info + 4), wav.u32(info + 12), wav.u32(info + 20)
    if not 0 < frames <= rate * 5 or not 8000 <= rate <= 192000 or channels not in (1, 2):
        raise ValueError("invalid or unsupported wave dimensions")
    samples = []
    for channel in wav.entries(info + 20):
        start = wav.ref(channel, data_start)
        byte_count = frames * 2 if codec == 1 else ((frames + 13) // 14) * 8
        if start + byte_count > data_end:
            raise ValueError("wave samples exceed data block")
        if codec == 1:
            samples.append(struct.unpack_from(f"<{frames}h", data, start))
        elif codec == 2:
            coefficients = wav.ref(channel + 8, channel)
            dsp = struct.unpack_from("<16hHhh", data, coefficients)
            samples.append(tuple(decode_dsp(data, start, frames, dsp[:16], dsp[17:19])))
        else:
            raise ValueError(f"unsupported wave codec {codec}")
    pcm = struct.pack(f"<{frames * channels}h", *(s for frame in zip(*samples) for s in frame))
    return pcm, rate, frames, channels, codec


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("sounds", nargs="+")
    args = parser.parse_args()
    archive = SoundArchive(args.archive.read_bytes())
    entries = {name: (index, entry) for name, index, entry in archive.sounds()}
    exported = []
    for name in dict.fromkeys(args.sounds):
        path = args.output / "wav" / f"{name}.wav"
        if path.parent != args.output / "wav" or "\\" in name or ":" in name:
            raise ValueError("invalid sound name")
        wave_data, record = archive.wave_for_sound(*entries[name])
        pcm, rate, frames, channels, codec = decode_wave(wave_data)
        path.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(path), "wb") as wav:
            wav.setparams((channels, 2, rate, frames, "NONE", "not compressed"))
            wav.writeframes(pcm)
        exported.append(dict(record, name=name, rate=rate, frames=frames, channels=channels,
                             duration_ms=round(frames * 1000 / rate, 2), codec=codec,
                             pcm_sha256=hashlib.sha256(pcm).hexdigest()))
    manifest = {"archive_sha256": hashlib.sha256(archive.data).hexdigest(), "sounds": exported}
    (args.output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
