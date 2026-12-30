"""Build the test APKs for a phone: megler.test.sound (a tone through AudioTrack, in front and behind), megler.test.calls (calls that come in: notifications with a full-screen intent).

    python tools/build-sound-test.py [sound] [calls]        (none named: both)
"""
import os
import sys
from pathlib import Path
import subprocess
import zipfile

root = Path(__file__).resolve().parents[1]
# The same defaults as tools/build-framework.sh.
sdk = Path(os.environ.get('MEGLER_ANDROID_SDK', str(Path.home()/'Documents')))
jdk = Path(os.environ.get('MEGLER_JDK', 'C:/Program Files/Java/jdk1.8.0_202'))
bt = sdk/'build-tools'/os.environ.get('MEGLER_BUILD_TOOLS_VERSION','29.0.3')
jar = sdk/'platforms'/os.environ.get('MEGLER_ANDROID_PLATFORM','android-29')/'android.jar'
def run(*args):
    subprocess.run([str(x) for x in args], check=True, cwd=root)
for name in sys.argv[1:] or ('sound', 'calls'):
    out = root/'build'/(name + '-test')
    for d in ('dex', 'classes'):
        (out/d).mkdir(parents=True, exist_ok=True)   # JDK 8's javac does not make its -d folder
    app, apk = root/'core/tests/app'/name, out/(name + '.apk')
    run(bt/'aapt2.exe','link','-I',jar,'--manifest',app/'AndroidManifest.xml','-o',apk)
    run(jdk/'bin/javac.exe','-source','8','-target','8','-encoding','UTF-8','-cp',jar,'-d',out/'classes',*sorted((app/'src').rglob('*.java')))
    run(jdk/'bin/jar.exe','cf',out/'classes.jar','-C',out/'classes','.')
    run(jdk/'bin/java.exe','-cp',bt/'lib/d8.jar','com.android.tools.r8.D8','--min-api','26','--lib',jar,'--output',out/'dex',out/'classes.jar')
    with zipfile.ZipFile(apk,'a',zipfile.ZIP_DEFLATED) as z:
        z.write(out/'dex/classes.dex','classes.dex')
    print(apk)
