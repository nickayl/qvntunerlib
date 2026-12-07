# Host configuration

`qvntuner --config <file>` reads at most 65536 bytes of `key=value` lines. Blank lines and lines beginning with `#` are ignored. Keys are command-line option names without `--`. Surrounding spaces and tabs are discarded. Only `carrier` may occur repeatedly. Boolean `verbose` and `discovery` accept `true` or `false`.

```ini
carrier=546000000
carrier=682000000
listen=127.0.0.1
port=5004
api-port=5005
discovery=false
```

- Command-line values override file values; a command-line carrier list or recording replaces the configured source. `--no-discovery` and `--no-verbose` turn off configured flags.
- Invalid entries are refused with their line and option; inaccessible files are refused by name. Effective options satisfy the command-line constraints.
- Credentials remain in the environment.
