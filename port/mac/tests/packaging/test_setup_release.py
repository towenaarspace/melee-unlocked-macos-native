"""No network, credentials or environment changes."""
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
import setup_release as setup


class EnvironmentTests(unittest.TestCase):
    def setUp(self):
        self.exists = False
        self.owner = {'type': 'User', 'id': 42}
        self.repo = {'full_name': setup.REPO, 'permissions': {'admin': True},
                     'owner': self.owner, 'default_branch': 'main'}
        self.env = {'deployment_branch_policy': {'custom_branch_policies': True},
                    'protection_rules': [{'type': 'required_reviewers',
                                          'reviewers': [{'type': 'User', 'reviewer': self.owner}]}]}
        self.rules = []
        self.writes = []
        self.secrets = set(setup.SECRETS)
        api = patch.object(setup, 'request', self.call)
        api.start()
        self.addCleanup(api.stop)

    def call(self, path, method='GET', data=None):
        if method != 'GET':
            self.writes.append((path, method))
            if method == 'PUT' and path == setup.ENV:
                self.assertFalse(self.exists)
                self.assertEqual(data['reviewers'], [{'type': 'User', 'id': 42}])
                self.assertTrue(data['deployment_branch_policy']['custom_branch_policies'])
                self.exists = True
            elif method == 'POST' and path == setup.RULES:
                self.rules.append(data)
            else:
                self.fail('Unexpected mutation')
            return {}
        if path == setup.BASE:
            return self.repo
        if path == setup.ENV:
            return self.env
        key = path.split('?')[0].split('/')[-1]
        if key == 'deployment-branch-policies':
            key = 'branch_policies'
        rows = {'environments': [{'name': 'mac-release'}] if self.exists else [],
                'branch_policies': self.rules, 'secrets': [{'name': k} for k in self.secrets],
                'variables': [{'name': k} for k in setup.VARIABLES]}[key]
        return {key: rows, 'total_count': len(rows)}

    def test_default_read_only(self):
        with self.assertRaisesRegex(ValueError, 'absent'):
            setup.check()
        self.assertFalse(self.writes)

    def test_create_once_and_recheck(self):
        setup.check(True)
        self.assertEqual({(r['type'], r['name']) for r in self.rules}, {('branch','main'), ('tag','v*')})
        self.assertEqual(len(self.writes), 3)
        self.writes.clear()
        setup.check(True)
        self.assertFalse(self.writes)

    def test_no_admin(self):
        self.repo['permissions']['admin'] = False
        with self.assertRaisesRegex(ValueError, 'administrator'):
            setup.check(True)
        self.assertFalse(self.writes)

    def test_no_weaken_existing(self):
        self.exists = True
        self.env['protection_rules'] = []
        with self.assertRaisesRegex(ValueError, 'owner review'):
            setup.check(True)
        self.assertFalse(self.writes)

    def test_missing_name(self):
        self.secrets.remove('MAC_NOTARY_KEY_ID')
        with self.assertRaisesRegex(ValueError, 'MAC_NOTARY_KEY_ID'):
            setup.check(True)

    def test_unexpected_policy(self):
        self.exists = True
        self.rules.append({'type': 'branch', 'name': '*'})
        with self.assertRaisesRegex(ValueError, 'deployment rules'):
            setup.check(True)
        self.assertFalse(self.writes)
