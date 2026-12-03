#!/usr/bin/env python3
"""Build compact, reproducible Slax input dictionaries from pinned sources."""

import argparse
from collections import defaultdict
from pathlib import Path
import re
import unicodedata
from zipfile import ZipFile


TONES = dict(zip('\u0304\u0301\u030c\u0300', '1234'))
HAN = re.compile(r'[〇㐀-䶿一-鿿豈-﫿]+')
INITIALS = dict(zip('b p m f d t n l g k h j q x zh ch sh r z c s'.split(),
                    '1 q a z 2 w s x e d c r f v 5 t g b y h n'.split()))
FINALS = dict(zip('a o e eh ai ei ao ou an en ang eng er i u v'.split(),
                  '8 i k , 9 o l . 0 p ; / - u j m'.split()))
DA_CHEN = '1qaz2wsxedcrfv5tgbyhnujm8ik,9ol.0p;/-'
PHONETIC_CODES = str.maketrans(DA_CHEN, ''.join(chr(ord('A') + i) for i in range(len(DA_CHEN))))
COMMON_CHINESE = set('您好 早上好 早安 晚上好 晚安 再见 请问 谢谢 不客气 对不起 没关系 '
                     '姓名 多少钱 小明'.split())


def pinyin(text):
    """Keep actual syllables and their tones from the source record."""
    text = text.lower().replace('u:', 'v')
    syllables = []
    for token in text.replace("'", ' ').split():
        tone = token[-1] if token[-1] in '12345' else '5'
        if token[-1] in '12345':
            token = token[:-1]
        token = unicodedata.normalize('NFD', token.replace('ü', 'v').replace('ê', 'E'))
        letters = []
        for char in token:
            if char in TONES:
                tone = TONES[char]
            elif char == '\u0308' and letters and letters[-1] == 'u':
                letters[-1] = 'v'
            elif char == '\u0302' and letters and letters[-1] == 'e':
                letters[-1] = 'E'
            else:
                letters.append(char)
        name = ''.join(letters)
        if re.fullmatch('[a-zE]{1,6}', name) is None:
            return ()
        syllables.append((name, tone))
    return tuple(syllables)


def zhuyin(name):
    """Encode a syllable using the standard Taiwanese keyboard positions."""
    initial = next((key for key in ('zh', 'ch', 'sh', name[:1])
                    if key in INITIALS and name.startswith(key)), '')
    final = name[len(initial):]
    if name.startswith('y'):
        final = 'v' + name[2:] if name.startswith('yu') else 'i' + name[1:].removeprefix('i')
    elif name.startswith('w'):
        final = 'u' + name[1:].removeprefix('u')
    elif initial in ('j', 'q', 'x'):
        final = final.replace('u', 'v', 1)
    if initial in ('zh', 'ch', 'sh', 'r', 'z', 'c', 's') and final == 'i':
        final = ''
    final = {'iu': 'iou', 'ui': 'uei', 'un': 'uen', 'vn': 'ven', 'in': 'ien',
             'ing': 'ieng', 'ong': 'ueng', 'iong': 'veng', 'ue': 'uE',
             've': 'vE', 'ie': 'iE'}.get(final, final)
    medial = ''
    if final.startswith(('i', 'u', 'v')):
        medial, final = FINALS[final[0]], final[1:]
    final = final.replace('E', 'eh')
    if final and final not in FINALS:
        return ''
    return (INITIALS.get(initial, '') + medial + FINALS.get(final, '')).translate(PHONETIC_CODES)


def chinese(sources, output, characters, words):
    """Select common CC-CEDICT words and supplement characters from Unihan."""
    frequencies = {}
    with (sources / 'essay.txt').open(encoding='utf-8') as file:
        for line in file:
            word, frequency = line.rstrip('\n').split('\t')
            frequencies[word] = int(frequency)
    readings = defaultdict(set)
    variants = defaultdict(dict)
    with ZipFile(sources / 'Unihan.zip') as archive:
        for name in ('Unihan_Readings.txt', 'Unihan_Variants.txt'):
            for line in archive.read(name).decode().splitlines():
                if not line.startswith('U+'):
                    continue
                code, field, value = line.split('\t')
                char = chr(int(code[2:], 16))
                if field == 'kMandarin':
                    for reading in value.split():
                        parts = pinyin(reading)
                        if parts:
                            readings[char].add(parts)
                elif field in ('kSimplifiedVariant', 'kTraditionalVariant'):
                    variants[char][field] = [chr(int(item[2:].split('<')[0], 16))
                                             for item in value.split()]

    entries = {}
    paired = set()
    pattern = re.compile(r'(\S+) (\S+) \[([^\[\]]+)\] ')
    with (sources / 'cedict_ts.u8').open(encoding='utf-8') as file:
        for line in file:
            match = pattern.match(line)
            if match is None:
                continue
            traditional, simplified, spelling = match.groups()
            if not (HAN.fullmatch(traditional) and HAN.fullmatch(simplified)):
                continue
            parts = pinyin(spelling)
            if not 1 <= len(parts) == len(simplified) == len(traditional) <= 6:
                continue
            entries[parts, simplified, traditional] = max(frequencies.get(traditional, 0),
                                                          frequencies.get(simplified, 0))
            if len(parts) == 1:
                paired.update(((parts, traditional), (parts, simplified)))

    for char, pronunciations in readings.items():
        if not HAN.fullmatch(char):
            continue
        forms = variants.get(char, {})
        for parts in pronunciations:
            if (parts, char) in paired:
                continue
            simplified = char if 'kSimplifiedVariant' not in forms else ''
            traditional = char if 'kTraditionalVariant' not in forms else ''
            # Use a variant only when Unihan records the same pronunciation for it.
            if not simplified:
                simplified = next((v for v in forms['kSimplifiedVariant']
                                   if HAN.fullmatch(v) and parts in readings.get(v, ())), '')
            if not traditional:
                traditional = next((v for v in forms['kTraditionalVariant']
                                    if HAN.fullmatch(v) and parts in readings.get(v, ())), '')
            if simplified or traditional:
                entries.setdefault((parts, simplified, traditional),
                                   max(frequencies.get(traditional, 0), frequencies.get(simplified, 0)))

    ranked = sorted(entries, key=lambda entry: (-entries[entry], entry))
    singles = [entry for entry in ranked if len(entry[0]) == 1]
    phrases = [entry for entry in ranked if len(entry[0]) > 1 and entries[entry] > 0]
    # Keep rarer syllables accessible even when their characters fall below the cutoff.
    seen = {parts[0][0] for parts, _, _ in singles[:characters]}
    selected = set(singles[:characters] + phrases[:words])
    selected.update(entry for entry in ranked if entry[1] in COMMON_CHINESE)
    for entry in singles[characters:]:
        name = entry[0][0][0]
        if name not in seen:
            selected.add(entry)
            seen.add(name)
    syllables = sorted({name for parts, _, _ in selected for name, _ in parts})
    with (output / 'zhuyin.tsv').open('w', encoding='utf-8', newline='\n') as file:
        for name in syllables:
            keys = zhuyin(name)
            if keys:
                file.write(f'{name}\t{keys}\n')
    with (output / 'chinese.tsv').open('w', encoding='utf-8', newline='\n') as file:
        for parts, simplified, traditional in sorted(
                selected, key=lambda entry: (''.join(part[0] for part in entry[0]), -entries[entry], entry)):
            reading = ''.join(name + tone for name, tone in parts)
            forms = [simplified] if traditional == simplified else [simplified, traditional]
            file.write('\t'.join([reading, *forms]) + '\n')


# SKK's trailing roman letter identifies the beginning of the inflected ending.
OKURI = {
    'a': 'あ', 'i': 'い いです', 'u': 'う', 'e': 'え', 'o': 'お',
    'k': 'く き か け こう きます かない かれる かせる きました',
    'g': 'ぐ ぎ が げ ごう ぎます がない ぎました',
    's': 'す し さ せ そう して した します しました さない',
    't': 'つ ち た て と った って ちます たない ちました',
    'd': 'だ で', 'n': 'ぬ に な ない なかった んだ んで にます',
    'b': 'ぶ び ば べ ぼう びます ばない びました べる べて べた べます べました べない',
    'm': 'む み ま め もう ます ました ません みます まない みました',
    'r': 'る り ら れ ろ ります らない られる りました',
    'w': 'わ わない', 'y': 'や', 'c': 'ち', 'z': 'ず', 'x': 'っ った って',
}
SKK_SUPPLEMENT = set('さとう すずき たかはし たなか いとう わたなべ やまもと なかむら こばやし '
                     'さいとう かとう よしだ やまだ ささき やまぐち まつもと いのうえ きむら '
                     'はやし しみず みm よn のn あそn'.split())


def japanese(sources, output):
    """Retain the SKK candidate order and explicit kana endings."""
    lines = (sources / 'SKK-JISYO.S').read_text(encoding='euc_jp').splitlines()
    extra = (sources / 'SKK-JISYO.M').read_text(encoding='euc_jp').splitlines()
    ordinary = {}
    inflected = defaultdict(list)
    for line in lines + [line for line in extra if line.split(' ', 1)[0] in SKK_SUPPLEMENT]:
        if line.startswith(';') or ' /' not in line:
            continue
        reading, values = line.split(' /', 1)
        candidates = [value.split(';')[0] for value in values.rstrip('/').split('/')
                      if value and not value.startswith(('(', '['))]
        if re.fullmatch('[ぁ-ゖー]+', reading):
            ordinary.setdefault(reading, []).extend(candidates)
        elif re.fullmatch('[ぁ-ゖー]+[a-z]', reading):
            for suffix in OKURI.get(reading[-1], '').split():
                inflected[reading[:-1] + suffix].extend(value + suffix for value in candidates)
    with (output / 'japanese.tsv').open('w', encoding='utf-8', newline='\n') as file:
        for reading in sorted(ordinary.keys() | inflected.keys()):
            words = dict.fromkeys(ordinary.get(reading, []) + inflected.get(reading, []))
            words.pop('', None)
            words.pop(reading, None)
            if words:
                file.write('\t'.join([reading, *words]) + '\n')
    with (output / 'SKK-NOTICE').open('w', encoding='utf-8', newline='\n') as file:
        file.write('\n'.join(lines[:25]) + '\n')
        file.write('\n'.join(line for line in extra[:50] if line.startswith(';;')) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sources', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--characters', type=int, default=5750)
    parser.add_argument('--words', type=int, default=3500)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    chinese(args.sources, args.output, args.characters, args.words)
    japanese(args.sources, args.output)
