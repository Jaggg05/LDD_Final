# SBPipe

SBPipe là driver thiết bị ký tự cho Linux, cung cấp hai thiết bị `/dev/sbpipe0` và `/dev/sbpipe1`, 
mỗi thiết bị có một bộ đệm vòng FIFO riêng để dữ liệu được đọc ra theo thứ tự ghi vào. Driver đã được kiểm thử trên máy ảo 
QEMU ARM64 với 4 CPU ảo, chạy Ubuntu 24.04.5 LTS và kernel `5.15.163-sbpipe`.

## Biên dịch trên Ubuntu WSL

Project sử dụng trình biên dịch chéo `aarch64-linux-gnu-gcc`. Hai Makefile của driver mặc định dùng cây mã nguồn kernel đã biên dịch tại `~/linux-5.15.163-arm64`, với phiên bản `5.15.163-sbpipe`.

Từ thư mục gốc của project, chạy lần lượt:

```bash
make -C driver
make -C negative
make -C tests
```

| Lệnh | File được tạo |
|---|---|
| `make -C driver` | Module chính `driver/sbpipe.ko` |
| `make -C negative` | Module đối chứng `negative/sbpipe_bad.ko` dùng để kiểm tra khả năng phát hiện lỗi đồng bộ |
| `make -C tests` | Ba chương trình kiểm thử `tests/test_sbpipe`, `tests/test_wait` và `tests/stress_test` |

Sau khi biên dịch, kiểm tra phiên bản kernel và kiến trúc của các file:

```bash
modinfo -F vermagic driver/sbpipe.ko
file tests/test_sbpipe tests/test_wait tests/stress_test
```

Trên môi trường của project, `vermagic` là `5.15.163-sbpipe SMP mod_unload aarch64`. Cả ba chương trình kiểm thử đều là file thực thi ARM aarch64 liên kết tĩnh.

## Chạy kiểm thử trên QEMU ARM64

Trong máy ảo, thư mục `/home/student/ldd` chứa sáu file: `sbpipe.ko`, `sbpipe_bad.ko`, `test_sbpipe`, `test_wait`, `stress_test` và `run_tests.sh`. Bắt đầu khi cả hai module đều đã được gỡ. Script sẽ tự nạp và gỡ từng module trong quá trình kiểm thử.

```bash
cd /home/student/ldd
sudo ./run_tests.sh
echo $?
```

Khi toàn bộ bộ kiểm thử đạt, script in `ALL CURRENT TESTS PASSED` và trả mã thoát `0`. Dòng `Logs saved in` cho biết thư mục chứa log của lần chạy.

## Kết quả kiểm thử

Kết quả thực nghiệm chính thức được ghi nhận trong lần chạy
`run-gvL6vy` trên QEMU ARM64 với 4 CPU ảo.

| Nội dung | Kết quả |
|---|---|
| Functional tests (T01–T12) | 12/12 PASS |
| Blocking and signal tests (T13–T17) | 5/5 PASS |
| Module removal protection (T18) | PASS |
| Stress test | PASS |
| Resource cleanup | PASS |
| Negative test | PASS |
| Kernel log check | PASS |
| Exit code | 0 |

### Stress test

| Thông số | Giá trị |
|---|---:|
| Writer threads | 4 |
| Reader threads | 4 |
| Record size | 64 bytes |
| Elapsed time | 61.285 s |
| Total sent | 3,041,056 |
| Total received | 3,041,056 |
| Total bytes | 194,627,584 |
| Missing records | 0 |
| Duplicate records | 0 |
| Data errors | 0 |
| Throughput | 3.03 MiB/s |

### Negative test

Module sbpipe_bad.ko cố ý giữ mutex trong khi chờ dữ liệu,
khiến tiến trình ghi không thể lấy mutex để ghi dữ liệu.

Test T13 phát hiện lỗi sau 4.075 giây với errno=110
(ETIMEDOUT) và trả về mã 42 đúng dự kiến.

Script xác nhận khả năng phát hiện lỗi đồng bộ và gỡ
module đối chứng sau khi kiểm thử.

### Log thực nghiệm

- [Test results](docs/run-gvL6vy/test_results.log)
- [Kernel log before testing](docs/run-gvL6vy/dmesg_before.log)
- [Kernel log after testing](docs/run-gvL6vy/dmesg.log)

### Kết luận

Toàn bộ 18 test case trên driver chính đều đạt.
Stress test không ghi nhận bản ghi bị mất, trùng lặp
hoặc sai dữ liệu. Bộ kiểm thử phát hiện thành công
lỗi đồng bộ được cố ý tạo ra trên driver đối chứng.
