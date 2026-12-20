"""Create an offline, unsigned Xcode archive of an already audited universal Mac app."""
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

NAME = 'MeleeUnlocked'
BUNDLE = 'co.yougame.meleeunlocked'
NO_SIGN = dict(CODE_SIGNING_ALLOWED='NO', CODE_SIGNING_REQUIRED='NO', CODE_SIGN_IDENTITY='')


def project(source):
    """Xcode copies the app's Contents tree. No sources, packages or signing steps."""
    objects = {}

    def obj(kind, **args):
        key = f'{len(objects)+1:024X}'
        objects[key] = dict(isa=kind, **args)
        return key

    def config(**settings):
        build = obj('XCBuildConfiguration', buildSettings=settings, name='Release')
        return obj('XCConfigurationList', buildConfigurations=[build],
                   defaultConfigurationIsVisible='0', defaultConfigurationName='Release')

    product = obj('PBXFileReference', explicitFileType='wrapper.application', includeInIndex='0',
                  path=NAME+'.app', sourceTree='BUILT_PRODUCTS_DIR')
    products = obj('PBXGroup', children=[product], name='Products', sourceTree='<group>')
    files, refs = [], []
    for item in sorted((source/'Contents').iterdir()):
        ref = obj('PBXFileReference', explicitFileType='folder' if item.is_dir() else 'file',
                  name=item.name, path=str(item.resolve()), sourceTree='<absolute>')
        refs.append(ref)
        files.append(obj('PBXBuildFile', fileRef=ref))
    group = obj('PBXGroup', children=[products, *refs], sourceTree='<group>')
    phase = obj('PBXCopyFilesBuildPhase', buildActionMask='2147483647', dstPath='Contents',
                dstSubfolderSpec='1', files=files, name='Copy audited app', runOnlyForDeploymentPostprocessing='0')
    settings = config(REGISTER_EXECUTION_POLICY_EXCEPTION='NO', ALWAYS_SEARCH_USER_PATHS='NO',
                      PRODUCT_NAME=NAME, EXECUTABLE_NAME=NAME+'Launcher', MACOSX_DEPLOYMENT_TARGET='15.0',
                      PRODUCT_BUNDLE_IDENTIFIER=BUNDLE, INSTALL_PATH='/Applications', SKIP_INSTALL='NO',
                      COPY_PHASE_STRIP='NO', STRIP_INSTALLED_PRODUCT='NO', DEPLOYMENT_POSTPROCESSING='NO',
                      GENERATE_INFOPLIST_FILE='NO', ONLY_ACTIVE_ARCH='NO', DSYM_FOLDER_PATH='',
                      DEBUG_INFORMATION_FORMAT='dwarf', ARCHS='arm64 x86_64', **NO_SIGN)
    target = obj('PBXNativeTarget', buildConfigurationList=settings, buildPhases=[phase], buildRules=[],
                 dependencies=[], name=NAME, productName=NAME, productReference=product,
                 productType='com.apple.product-type.application')
    root = obj('PBXProject', attributes={'LastUpgradeCheck': '1600'},
               buildConfigurationList=config(SDKROOT='macosx', SUPPORTED_PLATFORMS='macosx'),
               compatibilityVersion='Xcode 14.0', developmentRegion='en', hasScannedForEncodings='0',
               knownRegions=['en', 'Base'], mainGroup=group, productRefGroup=products,
               projectDirPath='', projectRoot='', targets=[target])
    return dict(archiveVersion='1', classes={}, objectVersion='56', objects=objects, rootObject=root)


def validate(archive, version):
    props = plistlib.loads((archive/'Info.plist').read_bytes())['ApplicationProperties']
    if (props.get('ApplicationPath') != 'Applications/'+NAME+'.app' or
            props.get('CFBundleIdentifier') != BUNDLE or
            props.get('CFBundleShortVersionString') != version or props.get('CFBundleVersion') != version or
            sorted(props.get('Architectures', [])) != ['arm64', 'x86_64'] or
            props.get('Team') or props.get('SigningIdentity')):
        raise ValueError('Unexpected local Xcode archive metadata')
    return archive/'Products'/props['ApplicationPath']


def create(source, destination, version, inventory):
    if destination.exists() or destination.is_symlink():
        raise FileExistsError('The Xcode archive already exists')
    before = inventory(source)
    with tempfile.TemporaryDirectory(dir=destination.parent) as scratch:
        work = Path(scratch)
        proj = work/(NAME+'.xcodeproj')
        proj.mkdir()
        (proj/'project.pbxproj').write_bytes(plistlib.dumps(project(source)))
        arc = work/(NAME+'.xcarchive')
        cmd = ['/usr/bin/xcodebuild', 'archive', '-project', proj, '-scheme', NAME,
               '-configuration', 'Release', '-destination', 'generic/platform=macOS',
               '-archivePath', arc, '-derivedDataPath', work/'derived',
               '-disableAutomaticPackageResolution', '-skipPackageUpdates', '-jobs', '1',
               *(key+'='+value for key, value in NO_SIGN.items())]
        # Keep archives independent of the operator's Xcode account and build caches.
        env = dict(HOME=scratch, CFFIXED_USER_HOME=scratch, TMPDIR=scratch,
                   PATH='/usr/bin:/bin:/usr/sbin:/sbin', LANG='en_US.UTF-8')
        if os.environ.get('DEVELOPER_DIR'):
            env['DEVELOPER_DIR'] = os.environ['DEVELOPER_DIR']
        with (destination.parent/'xcode-archive.log').open('w') as log:
            subprocess.run(cmd, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=600, check=True)
        if inventory(validate(arc, version)) != before or inventory(source) != before:
            raise ValueError('Xcode changed the source files or executable permissions')
        arc.rename(destination)
