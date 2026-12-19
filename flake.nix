{
  description = "Goose compiler and development environment";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.11";

  outputs = { self, nixpkgs }:
    let
      forAllSystems = nixpkgs.lib.genAttrs [
        "aarch64-darwin"
        "aarch64-linux"
        "x86_64-linux"
      ];
    in
    {
      packages = forAllSystems (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in
        {
          default = self.packages.${system}.goose;
          goose = pkgs.stdenv.mkDerivation (finalAttrs: {
            pname = "goose";
            version = self.shortRev or self.dirtyShortRev or "dev";
            src = self;

            nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];

            cmakeFlags = [
              "-DGOOSE_VERSION=${finalAttrs.version}"
              "-DGOOSE_TCC_LIB_PATH=${placeholder "out"}/lib/goose/tcclib"
              "-DGOOSE_STDLIB_PATH=${placeholder "out"}/share/goose/stdlib"
            ];

            meta.mainProgram = "goose";
          });
        });

      devShells = forAllSystems (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in
        {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.goose ];
            packages = [ pkgs.git ];
          };
        });
    };
}
