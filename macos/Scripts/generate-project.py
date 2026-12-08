#!/usr/bin/env python3
from pathlib import Path
import hashlib, json, plistlib
root = Path(__file__).resolve().parents[1]
project = root / 'AliceHub.xcodeproj'
project.mkdir(exist_ok=True)
objects = {}
def uid(name): return hashlib.sha1(name.encode()).hexdigest()[:24].upper()
def put(key_name, **values):
    key=uid(key_name);objects[key]=values;return key
shared=['GameLibrary','LocalGameImport','LocalImportCleanup','GameDisplayScale','GamepadProfile','HubLanguage','HubLocalizedText','HubToolFiles','ArchiveExtractor','Iso9660Extractor']
paths=['App/AliceHubApp.swift','App/MacLibrary.swift','App/Localization.swift','App/MacCompatibility.swift','App/MacPaths.swift','App/MacGameSessions.swift','App/MacGameBundle.swift','App/MacPrivacyMode.swift','App/DownloadQueue.swift','App/DownloadQueueAdapters.swift','App/DownloadQueueView.swift'] + [str(p.relative_to(root)) for p in sorted((root/'Shared').glob('*.swift'))] + ['../ios/App/'+s+'.swift' for s in shared] + ['../ios/App/ArchiveExtract.c','../ios/App/ArchiveBridge.c']
refs=[];builds=[]
for path in paths:
    ref=put('ref:'+path,isa='PBXFileReference',lastKnownFileType='sourcecode.swift' if path.endswith('.swift') else 'sourcecode.c.c',path=path,sourceTree='<group>')
    refs.append(ref);builds.append(put('build:'+path,isa='PBXBuildFile',fileRef=ref))
product=put('product',isa='PBXFileReference',explicitFileType='wrapper.application',path='AliceHub.app',sourceTree='BUILT_PRODUCTS_DIR')
products=put('products',isa='PBXGroup',children=[product],name='Products',sourceTree='<group>')
group=put('rootgroup',isa='PBXGroup',children=refs+[products],sourceTree='<group>')
sources=put('sources',isa='PBXSourcesBuildPhase',buildActionMask=2147483647,files=builds,runOnlyForDeploymentPostprocessing=0)
frameworks=put('frameworks',isa='PBXFrameworksBuildPhase',buildActionMask=2147483647,files=[],runOnlyForDeploymentPostprocessing=0)
resources=put('resources',isa='PBXResourcesBuildPhase',buildActionMask=2147483647,files=[],runOnlyForDeploymentPostprocessing=0)
copy=put('copy',isa='PBXShellScriptBuildPhase',buildActionMask=2147483647,files=[],inputPaths=[],outputPaths=[],runOnlyForDeploymentPostprocessing=0,shellPath='/bin/bash',shellScript='"$SRCROOT/Scripts/stage-engines.sh"\n',name='Embed game engines and assets',alwaysOutOfDate=1)
projectConfigs=[];targetConfigs=[]
for config in ['Debug','Release']:
    projectConfigs.append(put('project:'+config,isa='XCBuildConfiguration',name=config,buildSettings={'SDKROOT':'macosx','MACOSX_DEPLOYMENT_TARGET':'13.0','CLANG_ENABLE_MODULES':'YES','CLANG_ENABLE_OBJC_ARC':'YES','GCC_C_LANGUAGE_STANDARD':'gnu11','SWIFT_VERSION':'5.0','ARCHS':'arm64'}))
    settings={'PRODUCT_NAME':'AliceHub','PRODUCT_BUNDLE_IDENTIFIER':'io.github.tomorrowx6.alicehub.macos.native','INFOPLIST_FILE':'App/Info.plist','GENERATE_INFOPLIST_FILE':'NO','CODE_SIGN_IDENTITY':'-','CODE_SIGN_STYLE':'Manual','ENABLE_HARDENED_RUNTIME':'NO','ENABLE_APP_SANDBOX':'NO','ENABLE_USER_SCRIPT_SANDBOXING':'NO','SWIFT_OBJC_BRIDGING_HEADER':'$(SRCROOT)/App/MacBridge.h','HEADER_SEARCH_PATHS':['$(SRCROOT)/../build-macos-deps/stage/include','$(inherited)'],'LIBRARY_SEARCH_PATHS':['$(SRCROOT)/../build-macos-deps/stage/lib','$(inherited)'],'OTHER_LDFLAGS':['$(inherited)','$(SRCROOT)/../build-macos-deps/stage/lib/libarchive.a','$(SRCROOT)/../build-macos-deps/stage/lib/liblzma.a','-lz','-liconv','-framework','CoreText'],'SWIFT_STRICT_CONCURRENCY':'minimal','SWIFT_OPTIMIZATION_LEVEL':'-Onone' if config=='Debug' else '-O','SWIFT_COMPILATION_MODE':'wholemodule' if config=='Release' else 'singlefile','COMBINE_HIDPI_IMAGES':'YES','LD_RUNPATH_SEARCH_PATHS':['$(inherited)','@executable_path/../Frameworks']}
    targetConfigs.append(put('target:'+config,isa='XCBuildConfiguration',name=config,buildSettings=settings))
projConfig=put('projectconfigs',isa='XCConfigurationList',buildConfigurations=projectConfigs,defaultConfigurationIsVisible=0,defaultConfigurationName='Release')
targetConfig=put('targetconfigs',isa='XCConfigurationList',buildConfigurations=targetConfigs,defaultConfigurationIsVisible=0,defaultConfigurationName='Release')
target=put('target',isa='PBXNativeTarget',buildConfigurationList=targetConfig,buildPhases=[sources,frameworks,resources,copy],buildRules=[],dependencies=[],name='AliceHub',productName='AliceHub',productReference=product,productType='com.apple.product-type.application')
proj=put('project',isa='PBXProject',attributes={'LastUpgradeCheck':'1600'},buildConfigurationList=projConfig,compatibilityVersion='Xcode 14.0',developmentRegion='en',hasScannedForEncodings=0,knownRegions=['en','zh-Hant','zh-Hans','ja','Base'],mainGroup=group,productRefGroup=products,projectDirPath='',projectRoot='',targets=[target])
def encode(value,indent=0):
    if isinstance(value,dict): return '{\n'+'\n'.join('\t'*(indent+1)+encode(k)+' = '+encode(v,indent+1)+';' for k,v in value.items())+'\n'+'\t'*indent+'}'
    if isinstance(value,list): return '('+', '.join(encode(x,indent) for x in value)+')'
    if isinstance(value,int):return str(value)
    return json.dumps(value,ensure_ascii=False)
(project/'project.pbxproj').write_text('// !$*UTF8*$!\n'+encode({'archiveVersion':1,'classes':{},'objectVersion':56,'objects':objects,'rootObject':proj})+'\n')
scheme=project/'xcshareddata/xcschemes';scheme.mkdir(parents=True,exist_ok=True)
ref=f'<BuildableReference BuildableIdentifier="primary" BlueprintIdentifier="{target}" BuildableName="AliceHub.app" BlueprintName="AliceHub" ReferencedContainer="container:AliceHub.xcodeproj"/>'
(scheme/'AliceHub.xcscheme').write_text(f'''<?xml version="1.0" encoding="UTF-8"?>
<Scheme LastUpgradeVersion="1600" version="1.3">
<BuildAction parallelizeBuildables="YES" buildImplicitDependencies="YES"><BuildActionEntries><BuildActionEntry buildForTesting="YES" buildForRunning="YES" buildForProfiling="YES" buildForArchiving="YES" buildForAnalyzing="YES">{ref}</BuildActionEntry></BuildActionEntries></BuildAction>
<LaunchAction buildConfiguration="Debug" selectedDebuggerIdentifier="Xcode.DebuggerFoundation.Debugger.LLDB" selectedLauncherIdentifier="Xcode.IDEFoundation.Launcher.LLDB" launchStyle="0" useCustomWorkingDirectory="NO" ignoresPersistentStateOnLaunch="NO" debugDocumentVersioning="YES" allowLocationSimulation="YES"><BuildableProductRunnable runnableDebuggingMode="0">{ref}</BuildableProductRunnable></LaunchAction>
<ProfileAction buildConfiguration="Release" shouldUseLaunchSchemeArgsEnv="YES" savedToolIdentifier="" useCustomWorkingDirectory="NO" debugDocumentVersioning="YES"><BuildableProductRunnable runnableDebuggingMode="0">{ref}</BuildableProductRunnable></ProfileAction>
<AnalyzeAction buildConfiguration="Debug"/><ArchiveAction buildConfiguration="Release" revealArchiveInOrganizer="YES"/>
</Scheme>''')
info=dict(CFBundleName='AliceHub',CFBundleDisplayName='AliceHub',CFBundleExecutable='$(EXECUTABLE_NAME)',CFBundleIdentifier='$(PRODUCT_BUNDLE_IDENTIFIER)',CFBundlePackageType='APPL',CFBundleShortVersionString='0.6.4',CFBundleVersion='19',CFBundleIconFile='AliceHub.icns',CFBundleDevelopmentRegion='en',CFBundleLocalizations=['en','zh-Hant','zh-Hans','ja'],LSMinimumSystemVersion='$(MACOSX_DEPLOYMENT_TARGET)',NSHighResolutionCapable=True,NSPrincipalClass='NSApplication',NSHumanReadableCopyright='AliceHub contributors — GPL-2.0; native macOS experimental port')
with (root/'App/Info.plist').open('wb') as f:plistlib.dump(info,f)
print(project)
