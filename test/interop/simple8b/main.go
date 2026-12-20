// Generate decimal Simple-8b words before applying any byte order.
package main

import (
	"bytes"
	"fmt"
	"math/rand"
	"os"
	"os/exec"

	"github.com/influxdata/influxdb/pkg/encoding/simple8b"
)

func record(data *bytes.Buffer, values []uint64) {
	words, err := simple8b.EncodeAll(append([]uint64(nil), values...))
	if err != nil {
		panic(err)
	}
	fmt.Fprint(data, len(values))
	for _, value := range values {
		fmt.Fprint(data, " ", value)
	}
	fmt.Fprint(data, " ", len(words))
	for _, word := range words {
		fmt.Fprint(data, " ", word)
	}
	fmt.Fprintln(data)
}

func main() {
	var data bytes.Buffer
	for selector, n := range []int{240, 120, 60, 30, 20, 15, 12, 10, 8, 7, 6, 5, 4, 3, 2, 1} {
		values := make([]uint64, n)
		for i := range values {
			if selector < 2 {
				values[i] = 1
				continue
			}
			width := 60 / n
			values[i] = (1 << width) - 1 - uint64(i)%(1<<width)
		}
		record(&data, values)
	}
	if len(os.Args) == 1 {
		if _, err := data.WriteTo(os.Stdout); err != nil {
			panic(err)
		}
		return
	}
	// Check that the implicit groups work even when followed by non-ones.
	values := make([]uint64, 361)
	for i := range values[:360] {
		values[i] = 1
	}
	record(&data, values)
	random := rand.New(rand.NewSource(29))
	for width := 1; width <= 60; width++ {
		for i := range values {
			values[i] = random.Uint64() & ((1 << width) - 1)
		}
		record(&data, values)
	}
	cmd := exec.Command(os.Args[1])
	cmd.Stdin = &data
	cmd.Stdout = os.Stdout
	cmd.Stderr = os.Stderr
	if err := cmd.Run(); err != nil {
		panic(err)
	}
}
