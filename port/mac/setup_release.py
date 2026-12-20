#!/usr/bin/env python3
"""Bootstrap the protected Mac release environment and check configuration names only."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import json
import subprocess
import sys

from release_github import REPO

BASE = 'repos/' + REPO
ENV = BASE + '/environments/mac-release'
RULES = ENV + '/deployment-branch-policies'
SECRETS = {'MAC_CERTIFICATE_B64', 'MAC_CERTIFICATE_PASSWORD', 'MAC_INPUT_TOKEN',
           'MAC_NOTARY_KEY_B64', 'MAC_NOTARY_KEY_ID', 'MAC_NOTARY_ISSUER'}
VARIABLES = {'MAC_INPUT_REPO', 'MAC_INPUT_TAG', 'MAC_INPUT_SHA256'}
POLICIES = {('branch', 'main'), ('tag', 'v*')}


def request(path, method='GET', data=None):
    args = ['gh', 'api', '--hostname', 'github.com', '--method', method, path]
    if data is not None:
        args.extend(['--input', '-'])
    result = subprocess.run(args, input=json.dumps(data) if data is not None else None,
                            capture_output=True, text=True, timeout=45)
    if result.returncode:
        raise ValueError(f'GitHub failed {method} {path}. Check gh authentication and repository administrator access.')
    return json.loads(result.stdout)


def records(path, key):
    page = request(path + '?per_page=100')
    if len(page[key]) != page['total_count']:
        raise ValueError('More than one page of results. Inspect the environment manually.')
    return page[key]


def check(create=False):
    repo = request(BASE)
    if repo['full_name'].lower() != REPO.lower() or not repo['permissions'].get('admin'):
        raise ValueError('A repository administrator is required.')
    owner = repo['owner']
    if owner['type'] != 'User' or repo['default_branch'] != 'main':
        raise ValueError('Repository owner or default branch changed. Review the deployment policy.')
    exists = any(e['name'].lower() == 'mac-release' for e in records(BASE+'/environments', 'environments'))
    if not exists:
        if not create:
            raise ValueError('mac-release is absent. Use --create to add a protected environment.')
        request(ENV, 'PUT', {'reviewers': [{'type': 'User', 'id': owner['id']}],
                             'deployment_branch_policy': {'protected_branches': False,
                                                          'custom_branch_policies': True}})
    env = request(ENV)
    policy = env.get('deployment_branch_policy') or {}
    reviews = [r for r in env['protection_rules'] if r['type'] == 'required_reviewers']
    if not policy.get('custom_branch_policies') or not any(
            rev['type'] == 'User' and rev['reviewer']['id'] == owner['id']
            for rule in reviews for rev in rule['reviewers']):
        raise ValueError('Require owner review and selected branches and tags. Existing settings left unchanged.')
    if not exists:
        for kind, name in sorted(POLICIES):
            request(RULES, 'POST', {'type': kind, 'name': name})
    configured = {(p['type'], p['name']) for p in records(RULES, 'branch_policies')}
    if configured != POLICIES:
        raise ValueError('Check deployment rules. Expected only main branch and v* tags. No secrets changed.')
    print('Environment and deployment rules verified.')
    missing = []
    for kind, required in [('secrets', SECRETS), ('variables', VARIABLES)]:
        missing.extend(sorted(required - {row['name'] for row in records(ENV+'/'+kind, kind)}))
    if missing:
        raise ValueError('Missing configuration names: ' + ', '.join(missing))
    print('All required names exist. Values and signing still require a draft run.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--create', action='store_true', help='Create mac-release only if it does not exist')
    try:
        check(parser.parse_args().create)
    except (OSError, subprocess.TimeoutExpired, ValueError, KeyError) as err:
        sys.exit(str(err))
