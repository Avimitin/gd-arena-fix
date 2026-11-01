"""Read literal profile data for developer probes from the C++ source of truth.

Profiles use literal designated initializers, or profile_variant to share a
verified base table. Addresses and instruction bytes stay in game_profile.h.
This reader rejects missing/unsupported profiles rather than guessing offsets.
"""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


def read_profile(sha256):
    header = (ROOT / 'src/game_profile.h').read_text(encoding='utf-8')
    profiles = dict(re.findall(r'inline constexpr Profile (\w+)\s*\{(.*?)\n\};', header, re.S))
    variants = re.findall(
        r'inline constexpr Profile (\w+)\s*=\s*profile_variant\(\s*'
        r'(\w+)\s*,\s*"[^"]+"\s*,\s*"([0-9a-f]{64})"\s*\);', header, re.S)
    base_name = next((base for _, base, digest in variants if digest == sha256), None)
    if base_name is not None and base_name not in profiles:
        raise ValueError('variant must reference a literal central profile')
    for profile_name, body in profiles.items():
        digest = re.search(r'\.sha256\s*=\s*"([0-9a-f]{64})"', body)
        if not digest:
            continue
        if base_name is not None and profile_name != base_name:
            continue
        if base_name is None and digest[1] != sha256:
            continue
        result = {'sha256': sha256}
        for name, value in re.findall(r'\.(\w+)\s*=\s*(0x[0-9a-fA-F]+)\s*,', body):
            result[name] = int(value, 16)
        for name, values in re.findall(r'\.(\w+)\s*=\s*\{((?:\s*0x[0-9a-fA-F]+\s*,?)+)\}', body):
            result[name] = [int(value, 16) for value in re.findall(r'0x[0-9a-fA-F]+', values)]
        for name, value, signature in re.findall(r'\.(\w+)\s*=\s*\{(0x[0-9a-fA-F]+),\s*\{([^}]+)\}', body):
            result[name] = {'address': int(value, 16),
                            'signature': bytes(int(x.strip(), 0) for x in signature.split(',') if x.strip())}
        return result
    raise ValueError('unsupported game image: no matching central profile')


def check_variants():
    header = (ROOT / 'src/game_profile.h').read_text(encoding='utf-8')
    for base, digest in re.findall(
            r'profile_variant\(\s*(\w+)\s*,\s*"[^"]+"\s*,\s*"([0-9a-f]{64})"\s*\);', header, re.S):
        body = re.search(r'inline constexpr Profile ' + re.escape(base) + r'\s*\{(.*?)\n\};', header, re.S)
        base_digest = re.search(r'\.sha256\s*=\s*"([0-9a-f]{64})"', body[1])[1]
        original, variant = read_profile(base_digest), read_profile(digest)
        assert variant.pop('sha256') == digest
        original.pop('sha256')
        assert variant == original, 'variant probes must inherit the complete base address table'
        changed_digest = ('0' if digest[0] != '0' else '1') + digest[1:]
        try:
            read_profile(changed_digest)
        except ValueError:
            pass
        else:
            raise AssertionError('near-matching variant hash must be rejected')
    print('PASS: verified variants inherit probe addresses and still require exact hashes')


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
    check_variants()
