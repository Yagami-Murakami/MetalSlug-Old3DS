# Source publication policy / Política de publicação

This project follows the upstream bring-your-own-ROM approach.

- Publish only source and assets that may legally be redistributed, local build and verification scripts, documentation, and reviewed patches.
- Retain original MIT copyright and license notices from upstream and the separate notices for every dependency. Do not apply an umbrella license to third-party material.
- Do not upload game or BIOS dumps, generated recompilation output, ROM-derived data or binaries, ROM-containing archives, game-derived test fixtures or artwork without redistribution permission.
- Review submodules and their pinned revisions. Modified submodule source must be made available in a properly licensed repository or as reviewed patches, not lost in a gitlink.
- Review logs, configuration, screenshots, and assets for confidential data and rights before publishing.
- Review the entire Git history, not just the working tree; .gitignore cannot remove already tracked data.
- Use a clean export, an explicit allowlist, inspect the staged diff and scan for credentials and copyrighted game data before pushing.
- Only claim reproducible build support after a clean clone has successfully built with independently supplied ROM dumps.

The original code is available at https://github.com/sp00nznet/metalslug under its original license. Metal Slug and Nintendo trademarks are used descriptively; this is an unofficial project.
