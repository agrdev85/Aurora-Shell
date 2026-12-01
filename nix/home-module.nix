{
  config,
  pkgs,
  lib,
  ...
}:
let
  cfg = config.programs.aurora;
  jsonFormat = pkgs.formats.json { };
  tomlFormat = pkgs.formats.toml { };

  finalPackage =
    if cfg.package == null || cfg.extraPackages == [ ] then
      cfg.package
    else
      pkgs.symlinkJoin {
        name = "${cfg.package.name}-wrapped";
        paths = [ cfg.package ];
        nativeBuildInputs = [ pkgs.makeWrapper ];
        postBuild = ''
          wrapProgram $out/bin/aurora-shell \
            --prefix PATH : ${lib.makeBinPath cfg.extraPackages}
        '';
        meta = cfg.package.meta;
      };

  generateConfig =
    format: name: value:
    if lib.isString value then
      pkgs.writeText name value
    else if builtins.isPath value || lib.isStorePath value then
      value
    else
      format.generate name value;

  generateToml = generateConfig tomlFormat;
  generateJson = generateConfig jsonFormat;
in
{
  # Disable the home-manager module to avoid conflicts
  # The module got turned into a folder on 2026-09-30. Disable both old and new.
  disabledModules = [
    "programs/aurora.nix"
    "programs/aurora"
  ];

  imports = [
    (lib.mkRenamedOptionModule
      [ "programs" "aurora" "validateConfig" ]
      [ "programs" "aurora" "checkConfig" ]
    )
  ];

  options.programs.aurora = {
    enable = lib.mkEnableOption "aurora, a lightweight Wayland shell and bar";

    systemd.enable = lib.mkEnableOption "a systemd user service for aurora";

    package = lib.mkPackageOption pkgs "aurora" { nullable = true; };

    extraPackages = lib.mkOption {
      type = lib.types.listOf lib.types.package;
      default = [ ];
      example = lib.literalExpression "[ pkgs.gpu-screen-recorder pkgs.slurp ]";
      description = ''
        Packages added to Aurora's PATH, for example commands used by plugins.
        The module wraps the selected package without rebuilding Aurora.
        Requires programs.aurora.package to be non-null.
      '';
    };

    checkConfig = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Validate the configuration file at build time.";
    };

    settings = lib.mkOption {
      type =
        with lib.types;
        oneOf [
          tomlFormat.type
          str
          path
        ];
      default = { };
      description = ''
        Default settings for aurora, Can be written as:
          - A Nix attrset (converted to TOML via nixpkgs' tomlFormat)
          - A raw TOML string
          - A path to a `.toml` file

        See <https://docs.aurora.dev/aurora/configuration/> for more information and examples.

        Note: these settings can still be overwritten at runtime via the settings menu.
      '';
      example = lib.literalExpression ''
        shell = {
          font = "JetBrainsMono Nerd Font";
          settings_show_advanced = true;
        };

        theme = {
          mode = "dark";
          source = "builtin";
          builtin = "Catppuccin";
        };
      '';
    };

    customPalettes = lib.mkOption {
      type =
        with lib.types;
        attrsOf (oneOf [
          jsonFormat.type
          str
          path
        ]);
      default = { };
      description = ''
        Custom color pallete options.

        See <https://docs.aurora.dev/aurora/theming/palette/#custom-palette-files>.
      '';
    };
  };

  config = lib.mkIf cfg.enable {
    systemd.user.services.aurora = lib.mkIf cfg.systemd.enable {
      Unit = {
        Description = "Aurora - A lightweight Wayland shell and bar";
        Documentation = "https://docs.aurora.dev/aurora/";
        PartOf = [ config.wayland.systemd.target ];
        After = [ config.wayland.systemd.target ];
        Before = lib.remove config.wayland.systemd.target [ "graphical-session.target" ];
        X-Restart-Triggers =
          lib.optional (cfg.settings != { }) "${config.xdg.configFile."aurora/config.toml".source}"
          ++ lib.mapAttrsToList (
            name: _: "${config.xdg.configFile."aurora/palettes/${name}.json".source}"
          ) cfg.customPalettes;
      };

      Service = {
        Type = "notify";
        ExecStart = lib.getExe finalPackage;
        Restart = "on-failure";
      };

      Install.WantedBy = [ config.wayland.systemd.target ];
    };

    home.packages = lib.optional (finalPackage != null) finalPackage;

    xdg = {
      configFile = lib.mkMerge [
        (lib.mkIf (cfg.settings != { }) {
          "aurora/config.toml".source =
            let
              rawConfig = generateToml "config.toml" cfg.settings;
            in
            if cfg.checkConfig && cfg.package != null then
              pkgs.runCommand "aurora-config.toml" { } ''
                ${lib.getExe finalPackage} config validate ${rawConfig}
                cp ${rawConfig} $out
              ''
            else
              rawConfig;
        })
        (lib.mapAttrs' (
          name: palette:
          lib.nameValuePair "aurora/palettes/${name}.json" {
            source = generateJson "${name}-palette.json" palette;
          }
        ) cfg.customPalettes)
      ];
    };

    assertions = [
      {
        assertion = cfg.extraPackages == [ ] || cfg.package != null;
        message = "programs.aurora.package cannot be null when programs.aurora.extraPackages is non-empty";
      }
      {
        assertion = !cfg.systemd.enable || cfg.package != null;
        message = "programs.aurora.package cannot be null when programs.aurora.systemd.enable is true";
      }
    ];
  };

  _class = "homeManager";
}
