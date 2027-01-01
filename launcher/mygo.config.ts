export default {
  name: "Warzone Mobile Recompiled",
  identifier: "com.thedavidweng.warzone-mobile-recomp",
  slug: "wzm-launcher",
  version: "0.1.11", // x-release-please-version
  copyright: "Copyright (C) 2026 the warzone-mobile-recomp contributors",
  resources: ["../recompiler", "../runtime", "../targets", "../tools", "../LICENSE", "../NOTICE.md", "internal/view/fonts/OFL.txt"],
  i18n: { dir: "locales", source: "en" },
  updates: {
    github: "thedavidweng/warzone-mobile-recomp",
    publicKey: "IqMEPML/H1AKMs5z5lMqTpXrB3XGqfUuDoqfq9+aguM=",
    changelog: "../CHANGELOG.md",
  },
  macos: {
    minimumSystemVersion: "14.4",
    ...(process.env.MYGO_MACOS_SIGN_COMMAND
      ? { signCommand: process.env.MYGO_MACOS_SIGN_COMMAND }
      : {}),
  },
  linux: {
    comment: "Install, update and play Warzone Mobile Recompiled",
    categories: ["Game"],
    webview: false,
    // One file that runs on SteamOS, where packages do not last, and an archive with install.sh.
    formats: ["appimage"],
  },
};
