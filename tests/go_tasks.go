package main

import (
	"fmt"
	"os/exec"
	"runtime"
	"strings"
	"sync"
	"time"
)

type T struct{ v map[string]int }

func work(n int, wg *sync.WaitGroup, out chan<- int) {
	defer wg.Done()
	m := map[int][]byte{}
	for i := 0; i < 20000; i++ {
		m[i%500] = make([]byte, 100+i%3000)
	}
	time.Sleep(time.Millisecond)
	out <- len(m) + n
}
func main() {
	var wg sync.WaitGroup
	out := make(chan int, 64)
	for i := 0; i < 32; i++ {
		wg.Add(1)
		go work(i, &wg, out)
	}
	wg.Wait()
	close(out)
	s := 0
	for v := range out {
		s += v
	}
	runtime.GC()
	name := func() string { pc, _, _, _ := runtime.Caller(1); return runtime.FuncForPC(pc).Name() }()
	rec := func() (r any) { defer func() { r = recover() }(); var t *T; _ = t.v["a"]; return nil }()
	b, err := exec.Command("/bin/echo", "child").Output()
	fmt.Println("go ok", s, name, strings.Contains(fmt.Sprint(rec), "nil pointer"), strings.TrimSpace(string(b)), err, runtime.GOARCH)
}
