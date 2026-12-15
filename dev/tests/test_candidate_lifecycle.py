"""Candidate authorization closure matrix (no package/build/deploy operations).

Contract                         Evidence
Cross-version default            test_candidate_access: new_version/new_publisher
Explicit rotation only           test_candidate_access: rotation/lost_response
CAS winner same/newer version    tests below; active credentials never promoted
Original installed authorization opt-in restoration below, both signed profiles
Candidate discovery feedback     worker.test.mjs manifest candidate feedback;
                                native update_client/presentation/UI contracts

SP release_slots.candidate_code defaults preserve_existing=False; its explicit
preserve option is a reference, not CRF policy. The manifest response header
distinguishes rejected authorization from no active candidate without blocking
public discovery. Worker deployment and native validation remain coordinated.
"""
import base64
import configparser
import copy
import hashlib
import json
import os
from pathlib import Path
import unittest

import test_candidate_access as fixtures
from test_candidate_access import Session, Store


class CandidateConcurrencyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        fixtures.CandidateAccessTests.setUpClass()
        cls.helper = fixtures.CandidateAccessTests()

    def test_same_version_rotation_winner_is_not_overwritten(self):
        helper = self.helper
        session = Session()
        first = helper.batch(session, Store())
        from candidate_access import CandidateCodeCodec
        codec = CandidateCodeCodec(helper.key, 'Sample')
        winner_code = '654321' if first['code'] != '654321' else '123456'
        session.winner = codec.seal(winner_code, '1.0-beta-2')
        store = Store()
        store.put('candidate-code', json.dumps(first).encode())
        result = helper.batch(session, store, '1.0-beta-2')
        self.assertEqual(result['code'], winner_code)
        self.assertEqual(json.loads(store.get('candidate-code')), first)
        self.assertEqual(session.writes, 1)

    def test_newer_concurrent_family_fails_without_local_promotion(self):
        helper = self.helper
        session = Session()
        first = helper.batch(session, Store())
        from candidate_access import CandidateCodeCodec
        session.winner = CandidateCodeCodec(helper.key, 'Sample').seal(first['code'], '1.0-beta-3')
        store = Store()
        with self.assertRaisesRegex(RuntimeError, 'different candidate version'):
            helper.batch(session, store, '1.0-beta-2')
        self.assertEqual(store.data, {})


@unittest.skipUnless(os.environ.get('FRAME_RESTORE_ORIGINAL_CANDIDATE') == '1',
                     'Requires explicit original-code restoration authorization')
class OriginalCandidateRestorationTests(unittest.TestCase):
    def test_restore_installed_original_and_verify_both_signed_profiles(self):
        from candidate_access import configured_codec, read_access, rotate_candidate_code
        from generate_application_info import load_application
        from publisher_secrets import PublisherSecrets
        from update_cloudflare import GatewaySession
        from update_package_format import verify_discovery
        import re

        root = Path(__file__).resolve().parents[2]
        settings = Path(r'C:\software\croundedframe-win-x64\config\settings.ini')
        original_bytes = settings.read_bytes()
        parser = configparser.ConfigParser(interpolation=None)
        parser.read_string(original_bytes.decode('utf-8-sig'))
        original = parser.get('update', 'internalCode', fallback='').strip()
        if not re.fullmatch('[0-9]{6}', original):
            raise RuntimeError('Original installed authorization missing or invalid')
        application = load_application(root / 'dev/config/application.json')
        store = PublisherSecrets(application['product'])
        token = store.get('gateway-token')
        if not token:
            raise RuntimeError('Product gateway credential missing')
        if os.environ.get('UPDATE_PROXY_URL', 'http://127.0.0.1:1081') != 'http://127.0.0.1:1081':
            raise RuntimeError('Only the authorized HTTP 127.0.0.1:1081 route is permitted')
        session = GatewaySession()
        origin = application['manifest_url'].rsplit('/manifest', 1)[0]
        token = token.decode()
        profiles = ('win-x64', 'linux-x64')

        def slots():
            return {p: {c: session.gateway(origin+'/admin/state/'+p+'/'+c,
                token, None, method='GET')[1]['state'] for c in ('public', 'candidate')} for p in profiles}

        before = slots()
        if any(not before[p]['candidate'] for p in profiles):
            raise RuntimeError('Both platform candidates are required before original-code restoration')
        codec = configured_codec(application, store)
        shared = read_access(session, origin, token)
        current = codec.open(shared['access'])
        if any(before[p]['candidate']['version'] != shared['access']['version'] for p in profiles):
            raise RuntimeError('Platform candidates do not share the authenticated version family')
        rotated = current != original
        if rotated:
            rotate_candidate_code(session, origin, token, application, profiles[0], store, code=original)
        after = slots()
        expected = copy.deepcopy(before)
        for p in profiles:
            expected[p]['candidate']['codeHash'] = hashlib.sha256(original.encode()).hexdigest()
        if after != expected:
            raise RuntimeError('Restoration changed public slots or signed candidate identities')
        evidence = []
        for p in profiles:
            for suffix in ('&channel=candidate', ''):
                with session.request(application['manifest_url']+'?profile='+p+suffix,
                                     headers={'X-Update-Code': original}) as response:
                    raw = response.read(256*1024+1)
                    if response.status != 200:
                        raise RuntimeError('Candidate discovery did not return a successful response')
                    if not suffix and response.headers.get('x-candidate-access') != 'authorized':
                        raise RuntimeError('Normal application discovery did not confirm candidate authorization')
                fields = verify_discovery(raw, base64.b64decode(application['public_key_der_base64'], validate=True),
                                          application['product'], version=after[p]['candidate']['version'])
                if fields['release_id'] != after[p]['candidate']['releaseId']:
                    raise RuntimeError('Signed discovery changed release identity')
            evidence.append(dict(profile=p, version=fields['version'], release_id=fields['release_id'], verified=True,
                                 explicit_candidate_verified=True, normal_application_discovery_verified=True,
                                 normal_candidate_access='authorized'))
        if settings.read_bytes() != original_bytes:
            raise RuntimeError('Installed read-only configuration changed externally during audit')
        if slots() != after:
            raise RuntimeError('Release slots changed during final verification')
        report = dict(original_code_restored=True, rotation_required=rotated,
                      public_slots_unchanged=True, signed_identities_unchanged=True, evidence=evidence)
        path = root / 'build/update-channel/original-candidate-restoration.json'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(report, indent=2), encoding='utf-8')
        print(json.dumps(report), flush=True)
