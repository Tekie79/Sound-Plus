#!/usr/bin/env python3
"""Create the SoundPlus self-signed code-signing identity once on the signing Mac.

The private key lives only in its own keychain (never the login keychain, Git or the release output).
That keychain's random password is kept in the login keychain as a generic password that only the
`security` tool reads. The public certificate is exported to resources/signing so the release script and
recipients can pin it. Creation refuses to replace an existing identity: replacing it changes the
designated requirement, so macOS would treat later builds as a different app (permissions reset).
"""
import argparse
import hashlib
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import release_macos as release  # noqa: E402

CONFIG = """[req]
distinguished_name=dn
prompt=no
x509_extensions=ext
[dn]
CN={name}
O=SoundPlus
[ext]
basicConstraints=critical,CA:false
keyUsage=critical,digitalSignature
extendedKeyUsage=critical,codeSigning
subjectKeyIdentifier=hash
"""


def run(*args, expose=True):
    return release.command(*args, expose=expose)


def create(years):
    keychain = release.SELF_SIGNED_KEYCHAIN
    release.require(not keychain.exists(), f'{keychain} already exists; the identity is kept')
    release.require(not release.SELF_SIGNED_CERT.exists(), f'{release.SELF_SIGNED_CERT} already exists')
    existing = release.command('/usr/bin/security', 'find-generic-password', '-s', release.KEYCHAIN_SERVICE,
                               '-a', release.KEYCHAIN_ACCOUNT, check=False, expose=False)
    release.require(existing.returncode != 0, 'A signing keychain password is already stored; nothing was changed')
    password = secrets.token_hex(32)
    with tempfile.TemporaryDirectory(prefix='soundplus-identity-') as work:
        folder = Path(work)
        folder.chmod(0o700)
        (folder / 'cert.cnf').write_text(CONFIG.format(name=release.SELF_SIGNED_NAME))
        run('/usr/bin/openssl', 'req', '-x509', '-newkey', 'rsa:3072', '-nodes', '-sha256',
            '-days', str(365 * years), '-config', folder / 'cert.cnf',
            '-keyout', folder / 'key.pem', '-out', folder / 'cert.pem')
        transfer = secrets.token_hex(16)  # Protects only the temporary PKCS#12 file, deleted below.
        run('/usr/bin/openssl', 'pkcs12', '-export', '-inkey', folder / 'key.pem', '-in', folder / 'cert.pem',
            '-name', release.SELF_SIGNED_NAME, '-passout', 'pass:' + transfer, '-out', folder / 'id.p12', expose=False)
        run('/usr/bin/openssl', 'x509', '-in', folder / 'cert.pem', '-outform', 'DER',
            '-out', folder / 'cert.cer')
        der = (folder / 'cert.cer').read_bytes()
        try:
            run('/usr/bin/security', 'create-keychain', '-p', password, keychain, expose=False)
            run('/usr/bin/security', 'set-keychain-settings', keychain)  # No automatic lock timeout.
            run('/usr/bin/security', 'import', folder / 'id.p12', '-k', keychain, '-P', transfer,
                '-T', '/usr/bin/codesign', expose=False)
            run('/usr/bin/security', 'set-key-partition-list', '-S', 'apple-tool:,apple:,codesign:', '-s',
                '-k', password, keychain, expose=False)
            run('/usr/bin/security', 'add-generic-password', '-s', release.KEYCHAIN_SERVICE,
                '-a', release.KEYCHAIN_ACCOUNT, '-T', '/usr/bin/security', '-w', password, expose=False)
        except release.ReleaseError:
            if keychain.exists():
                release.command('/usr/bin/security', 'delete-keychain', keychain, check=False)
            raise
    release.SELF_SIGNED_CERT.parent.mkdir(parents=True, exist_ok=True)
    release.SELF_SIGNED_CERT.write_bytes(der)
    with release.self_signed_session() as fingerprint:
        print(f'Created {release.SELF_SIGNED_NAME}')
        print(f'  keychain     {keychain}')
        print(f'  certificate  {release.SELF_SIGNED_CERT.relative_to(release.ROOT)}')
        print(f'  SHA-1        {fingerprint}')
        print(f'  SHA-256      {hashlib.sha256(der).hexdigest().upper()}')


def show():
    with release.self_signed_session() as fingerprint:
        print(f'{release.SELF_SIGNED_NAME}: SHA-1 {fingerprint}, SHA-256 {release.digest(release.SELF_SIGNED_CERT).upper()}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    sub.add_parser('create').add_argument('--years', type=int, default=10)
    sub.add_parser('show')
    args = parser.parse_args()
    try:
        create(args.years) if args.action == 'create' else show()
    except release.ReleaseError as error:
        parser.exit(1, f'SoundPlus signing identity: {error}\n')
