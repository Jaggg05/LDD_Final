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

| Nội dung | Kết quả của lần chạy `run-GkE25w` |
|---|---|
| Stress test | Gửi và nhận đủ 3.014.734 bản ghi trong 61,324 giây |
| Tính toàn vẹn dữ liệu | 0 bản ghi mất, 0 bản ghi trùng, 0 lỗi dữ liệu |
| Thông lượng | 3,00 MiB/s |
| Kiểm thử đối chứng | Với `sbpipe_bad`, T13 phát hiện thao tác đọc hết thời gian chờ sau 4,204 giây và trả mã `42` đúng dự kiến |
| Kiểm tra log kernel | Script báo `[PASS] Kernel log check` |

Log gốc của lần chạy được lưu trong repository:

- [Kết quả kiểm thử](docs/run-GkE25w/test_results.log)
- [Log kernel trước khi chạy](docs/run-GkE25w/dmesg_before.log)
- [Log kernel sau khi chạy](docs/run-GkE25w/dmesg.log)
