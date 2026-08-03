# Penguin Chess Engine

Penguin provides two Release executables:

- `chess_engine`: the macOS graphical interface.
- `penguin_uci`: a terminal UCI engine for Cute Chess and other chess tools.

## Build

```sh
cmake --preset release
cmake --build --preset release --parallel
```

The UCI executable will be created at:

```text
build-release/penguin_uci
```

## UCI support

The engine supports the commands required for normal Cute Chess matches:

- `uci`, `isready`, `setoption`, and `ucinewgame`
- `position startpos moves ...`
- `position fen ... moves ...`
- `go depth ...`, `go movetime ...`, normal clock-based `go`, and `go infinite`
- `stop` and `quit`

Available options are `Threads`, `Move Overhead`, and `Default Depth`.

To test the executable manually, launch it and enter the commands below:

```sh
build-release/penguin_uci
```

```text
uci
isready
position startpos moves e2e4 e7e5
go depth 5
```

## Cute Chess match

Replace `/path/to/opponent` with another UCI engine executable:

```sh
cutechess-cli \
  -engine name=Penguin cmd="$PWD/build-release/penguin_uci" proto=uci option.Threads=1 \
  -engine name=Opponent cmd="/path/to/opponent" proto=uci option.Threads=1 \
  -each tc=10+0.1 timemargin=250 \
  -rounds 50 -games 2 -repeat -recover \
  -ratinginterval 10 \
  -pgnout penguin-match.pgn
```

For a fair comparison, give both engines the same thread count and hash
conditions. Use a balanced opening suite for serious testing by adding, for
example:

```sh
-openings file=/path/to/openings.pgn format=pgn order=random plies=8
```

Cute Chess reports the rating difference between the engines. An absolute
rating requires one or more reference engines whose ratings are known in the
same rating pool and at comparable time controls.
