"""Read literal profile data for developer probes from the C++ source of truth."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def _split_top(text):
    items, cur, depth, in_str = [], [], 0, False
    for ch in text:
        if ch == '"':
            in_str = not in_str
            cur.append(ch)
        elif not in_str and ch in '({':
            depth += 1
            cur.append(ch)
        elif not in_str and ch in ')}':
            depth -= 1
            cur.append(ch)
        elif not in_str and depth == 0 and ch == ',':
            items.append(''.join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    if ''.join(cur).strip():
        items.append(''.join(cur).strip())
    return items


def read_profile(sha256):
    header = (ROOT / 'src/game_profile.h').read_text(encoding='utf-8')
    p_match = re.search(r'struct Profile \{(.*?)\n\};', header, re.S)
    fields = []
    if p_match:
        for stmt in p_match[1].split(';'):
            stmt = stmt.strip()
            if not stmt:
                continue
            # Extract declarator names in order
            m = re.match(r'^(?:std::array<[^;]+?>|const char\s*\*|[\w:]+)\s+(.+)$', ' '.join(stmt.split()))
            if m:
                for part in m[1].split(','):
                    fields.append(part.strip().lstrip('*'))
    for body in re.findall(r'inline constexpr Profile \w+\s*\((.*?)\);', header, re.S):
        args = _split_top(body)
        if len(args) != len(fields):
            continue
        pairs = dict(zip(fields, args))
        if pairs.get('sha256', '').strip('"') != sha256:
            continue
        result = {'sha256': sha256}
        for name, val in pairs.items():
            if re.fullmatch(r'0x[0-9a-fA-F]+', val):
                result[name] = int(val, 16)
            elif m := re.fullmatch(r'S\(\s*(0x[0-9a-fA-F]+),\s*((?:"[0-9a-fA-F]+"\s*)+)\)', val):
                result[name] = {'address': int(m[1], 16),
                                'signature': bytes.fromhex(''.join(re.findall(r'"([0-9a-fA-F]+)"', m[2])))}
            elif m := re.fullmatch(r'(?:PT\(|\{\s*)(0x[0-9a-fA-F]+),\s*((?:"[0-9a-fA-F]+"\s*)+),.*', val, re.S):
                result[name] = {'address': int(m[1], 16),
                                'signature': bytes.fromhex(''.join(re.findall(r'"([0-9a-fA-F]+)"', m[2])))}
            elif re.fullmatch(r'(?:arr|\{)\s*(?:0x[0-9a-fA-F]+\s*,?\s*)+\}?', val):
                result[name] = [int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]+', val)]
        return result
    raise ValueError('unsupported game image: no matching central profile')


def check_address_location():
    address = re.compile(r'\b0x1[89a-fA-F][0-9a-fA-F]{7}(?:[uUlL]+)?\b')
    bad = []
    for directory in ('src', 'tests'):
        for path in (ROOT / directory).rglob('*'):
            if path.suffix not in ('.cpp', '.h', '.py') or path.name == 'game_profile.h':
                continue
            for line, text in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
                if address.search(text):
                    bad.append(f'{path.relative_to(ROOT)}:{line}')
    if bad:
        raise RuntimeError('game addresses must live in game_profile.h: ' + ', '.join(bad))
    print('PASS: game addresses are centralized in game_profile.h')


if __name__ == '__main__':
    check_address_location()
