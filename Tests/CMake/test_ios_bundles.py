"""Run on macOS with Xcode and Ninja: python3 Tests/CMake/test_ios_bundles.py"""
import plistlib
import subprocess
import tempfile
import unittest
from pathlib import Path


class IOSBundles(unittest.TestCase):
    def test_simulator_bundles(self):
        source = Path(__file__).resolve().parents[2] / "Examples/IPlugEffect"
        with tempfile.TemporaryDirectory() as tmp:
            build = Path(tmp)
            header = build / "custom config.h"
            configure = [
                "cmake", "-S", str(source), "-B", tmp, "-G", "Ninja",
                "-DCMAKE_SYSTEM_NAME=iOS", "-DCMAKE_OSX_SYSROOT=iphonesimulator",
                f"-DIPLUG2_IOS_CONFIG_HEADER={header}",
            ]

            def check_config(success=True):
                result = subprocess.run(configure, stdout=subprocess.PIPE,
                                        stderr=subprocess.STDOUT, text=True)
                self.assertEqual(result.returncode == 0, success, result.stdout)
                return result.stdout

            self.assertIn("using default iOS bundle ID", check_config())
            header.write_text('#define BUNDLE_DOMAIN "org" SUFFIX\n')
            self.assertIn("non-literal definitions", check_config())
            header.write_text('#define BUNDLE_MFR "Invalid Name"\n')
            self.assertIn("invalid BUNDLE_MFR", check_config(False))
            header.write_text('#define BUNDLE_DOMAIN "org"\n'
                              '#define BUNDLE_MFR "Test-Audio" // company\n'
                              '#define BUNDLE_NAME "Custom"\n')
            self.assertIn("Platform=SIMULATOR", check_config())
            subprocess.run(["cmake", "--build", tmp, "--target", "IPlugEffect-ios-app"], check=True)

            app = build / "out/IPlugEffect.app"
            extension = app / "PlugIns/IPlugEffectAppExtension.appex"
            framework = app / "Frameworks/IPlugEffectAU.framework"
            for bundle, suffix in [(app, ""), (extension, ".AUv3"), (framework, ".AUv3Framework")]:
                info = plistlib.loads((bundle / "Info.plist").read_bytes())
                self.assertEqual(info["CFBundleIdentifier"], "org.Test-Audio.Custom" + suffix)
                self.assertTrue((bundle / "IPlugEffect-iOS-MainInterface.storyboardc/Info.plist").is_file())
            self.assertTrue((app / "Roboto-Regular.ttf").is_file())
            self.assertFalse((extension / "Roboto-Regular.ttf").exists())


if __name__ == "__main__":
    unittest.main()
