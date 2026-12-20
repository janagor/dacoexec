// Reference filter for the Snappy interoperability test and offline fixtures.
package main

import (
	"bytes"
	"fmt"
	"io"
	"math/rand"
	"os"
	"os/exec"

	"github.com/golang/snappy"
)

func check(err error) {
	if err != nil {
		panic(err)
	}
}

func run(binary, mode string, input []byte) []byte {
	cmd := exec.Command(binary, mode)
	cmd.Stdin = bytes.NewReader(input)
	cmd.Stderr = os.Stderr
	out, err := cmd.Output()
	check(err)
	return out
}

func verify(binary string, input []byte) {
	raw := run(binary, "encode", input)
	decoded, err := snappy.Decode(nil, raw)
	check(err)
	if !bytes.Equal(decoded, input) || !bytes.Equal(run(binary, "decode", snappy.Encode(nil, input)), input) {
		panic("raw block mismatch")
	}
	framed := run(binary, "frame", input)
	decoded, err = io.ReadAll(snappy.NewReader(bytes.NewReader(framed)))
	check(err)
	if !bytes.Equal(decoded, input) {
		panic("C++ frame mismatch")
	}
	// Go emits nothing for a writer closed before its first write.
	if len(input) == 0 {
		return
	}
	var buf bytes.Buffer
	writer := snappy.NewBufferedWriter(&buf)
	_, err = writer.Write(input)
	check(err)
	check(writer.Close())
	if !bytes.Equal(run(binary, "unframe", buf.Bytes()), input) {
		panic("Go frame mismatch")
	}
}

func main() {
	if os.Args[1] == "verify" {
		rng := rand.New(rand.NewSource(42))
		for _, size := range []int{0, 1, 5, 60, 61, 256, 257, 65535, 65536, 65537, 131072, 150000} {
			noise := make([]byte, size)
			_, err := rng.Read(noise)
			check(err)
			verify(os.Args[2], noise)
			verify(os.Args[2], bytes.Repeat([]byte("abc"), size/3+1)[:size])
		}
		// Force a four-byte offset across a long uniform gap.
		prefix := []byte("unique prefix for a distant match")
		verify(os.Args[2], append(append(prefix, make([]byte, 70000)...), prefix...))
		fmt.Println("25 raw and framed cases passed")
		return
	}

	input, err := io.ReadAll(os.Stdin)
	check(err)
	var output []byte
	switch os.Args[1] {
	case "encode":
		output = snappy.Encode(nil, input)
	case "decode":
		output, err = snappy.Decode(nil, input)
		check(err)
	case "frame":
		w := snappy.NewBufferedWriter(os.Stdout)
		_, err = w.Write(input)
		check(err)
		check(w.Close())
		return
	case "unframe":
		output, err = io.ReadAll(snappy.NewReader(bytes.NewReader(input)))
		check(err)
	default:
		panic("unknown mode")
	}
	_, err = os.Stdout.Write(output)
	check(err)
}
