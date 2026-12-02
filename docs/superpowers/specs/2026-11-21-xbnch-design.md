# xbnch — Tasarım Dokümanı

Tarih: 2026-11-21 · Durum: onay bekliyor · Çalışma adı: `xbnch` (sonra değişebilir)

## 1. Amaç ve neden

Linux'ta herkesin kurup kullanabileceği, açık kaynak, eBPF tabanlı küçük bir
teşhis aracı. İki iş yapar:

1. **`xbnch why`**: "Sistem neden yavaş?" sorusunu tek komutla cevaplar.
   Hangi süreçlerin CPU, disk ya da bellek yüzünden beklediğini ve buna kimin
   sebep olduğunu sayılarla gösterir.
2. **`xbnch syscalls`**: Bir süreç ya da komut için syscall başına sayı ve
   gecikme histogramı verir. `strace -c` gibi, ama hedef süreci belirgin
   şekilde yavaşlatmadan.

**Neden:**
- Sahibin uzun vadeli hedefi bu aracın Linux çekirdeğinin `tools/` ağacına ya
  da çekirdek çevresindeki resmi araç setlerine (ör. bcc `libbpf-tools`)
  kabul edilmesi. Bu yüzden baştan çekirdek uyumlu yazılıyor.
- Kısa vadeli hedef, Claude'un açık kaynak programına başvurabilecek, herkese
  açık, aktif ve belgeli bir proje olması.

**Neden fark yaratır:** Bugün bu soruları cevaplamak için `strace`, `perf`,
`runqlat`, `offcputime`, `iostat`, `vmstat`, `/proc/pressure` gibi araçları
ayrı ayrı çalıştırıp sonuçları kafanda birleştirmen gerekiyor. `strace` de
hedef süreci kat kat yavaşlatıyor. xbnch bunları tek binary'de, düşük yükle
ve tek bir okunabilir sonuçla verir.

## 2. Hedefler

- **G1:** `xbnch syscalls` bir PID'i, bir komutu ya da tüm sistemi izler.
  Syscall başına sayı, toplam, ortalama ve en büyük süre ile log2 gecikme
  histogramı gösterir.
- **G2:** `xbnch why` belirli bir süre (varsayılan 10 sn) örnek alır ve iki
  liste verir:
  - **Bekleyenler (mağdurlar):** CPU sırası bekleme, disk/uyku bekleme
    (D state), bellek geri kazanma (direct reclaim) süresine göre sıralı süreçler.
  - **Tüketenler (sebep olanlar):** CPU zamanı, disk okuma/yazma baytı.

  En üstte tek satırlık bir hüküm verir (ör. `CPU contention: 'make' (pid
  4211) used 2.9 of 3 CPUs; 14 tasks waited 31.2 s total for CPU`). Hüküm
  her zaman yanındaki sayılarla desteklenir.
- **G3:** Düşük yük. Ölçülebilir hedefler (sahibin 2026-11-21 kararıyla
  güncellendi, bkz. 12.10):
  - **Sürüm kapısı (zorunlu):**
    - Tipik yükte (`gzip`, derleme) yavaşlama **%5'in altında**.
    - **Her** ölçülen yükte `strace -c -f`'ten **en az 10 kat az** yavaşlatma.
  - **Ölçülür ve yayınlanır, %5 kapısı yok:** Syscall yoğun yükler
    (döngüde `getppid()`, çok sayıda küçük önbellekli dosyayla `tar`). Her
    syscall'ın süresini ölçmenin bu yüklerde bir alt sınırı var (bkz. 12.10).
  - Ölçüm koşulları: CPU mitigations varsayılan (açık), iş yükü tek CPU'ya
    sabitlenmiş (`taskset`), 5 tekrarın medyanı, sadece izlenen komutun
    süresi (aracın başlangıcı hariç).
  - `why` 10 sn çalışırken kendi CPU kullanımı bir çekirdeğin **%2'sinden** az olmalı.
  - Ölçümler `bench/` altındaki betikle tekrarlanabilir ve sonuçlar README'de
    yayınlanır.
- **G4:** Tek binary. Çalışma anında LLVM/BCC/Python gerekmez, sadece
  libbpf (dinamik ya da statik bağlı). Farklı çekirdek sürümlerinde yeniden
  derleme gerekmez (CO-RE).
- **G5:** Hem insan için okunur metin hem de `--json` ile makine çıktısı.
- **G6:** Kod çekirdek stiline uyar: `scripts/checkpatch.pl` temiz, SPDX
  lisans başlıkları, her commit'te `Signed-off-by` (DCO).

## 3. Hedef olmayanlar (v0.1 için)

- Grafik arayüz, web paneli, sürekli çalışan izleme servisi/daemon.
- x86_64 dışı mimariler. arm64 v0.2 hedefi, ama syscall tablosu ve
  BPF kodu mimariye bağımlı kısımları baştan ayrı tutmalı.
- Konteyner/cgroup bazlı gruplama (v0.2 adayı).
- Ağ gecikmesi teşhisi.
- 5.15'ten eski çekirdekler.
- Dışa açık, kararlı kütüphane API'si. İç kod `lib/` + CLI olarak ayrılır, ama
  `libxbnch` API'si araç oturunca (v0.2+) yayınlanır.

## 4. Anti-hedefler (çalışsa bile başarısızlık sayılır)

- Aracın kendisinin ölçtüğü sistemi fark edilir şekilde yavaşlatması.
- Kanıtsız hüküm: "suçlu bu" deyip sayıları göstermemek ya da tek bir
  ölçüme bakıp yanlış süreci suçlamak. Emin değilse "belirgin bir darboğaz
  bulunamadı" demeli.
- Çalışma anında derleyici, Python ya da bcc gerektirmek.
- Çekirdek ekibinin kabul etmeyeceği yapılar: GPL uyumsuz lisans, çekirdek
  stiline aykırı kod, belgelenmemiş sihirli sabitler.

## 5. Kısıtlar

- **Dil:** C (C11). BPF programları C ile, `clang -target bpf` ile derlenir.
- **Kütüphane:** libbpf ≥ 1.0, CO-RE, `bpftool gen skeleton`.
- **Lisans:** Tüm dosyalarda `SPDX-License-Identifier: GPL-2.0 OR BSD-2-Clause`
  (libbpf ve libbpf-tools ile aynı). BPF programlarındaki lisans dizesi
  `"Dual BSD/GPL"`.
- **Çekirdek:** ≥ 5.15 (Ubuntu 22.04), `CONFIG_DEBUG_INFO_BTF=y`. Sadece
  test edilen çekirdekler "destekleniyor" diye yazılır (bkz. 12.8).
- **Yetki:** v0.1'de root gerekir. `CAP_BPF` + `CAP_PERFMON` en iyi çaba
  (bkz. 12.6). Yetki yoksa açık bir hata mesajı.
- **Dağıtımlar:** Ubuntu 22.04+, Debian 12+. Fedora en iyi çaba.
- **Geliştirme/test sunucusu:** VMware ESXi üzerinde Ubuntu 24.04, çekirdek
  6.8, 3 vCPU, 3 GB RAM. Donanım performans sayaçları sanal makinede
  güvenilir değil, bu yüzden tasarım donanım sayaçlarına dayanmaz.
- **Dil (metin):** Kod, yorumlar, README, CLI çıktısı ve commit mesajları
  İngilizce (uluslararası katkı ve çekirdek listesi için). Bu tasarım
  dokümanı sahibin onayı için Türkçe.

## 6. Yaklaşımlar

| | Yaklaşım | Artı | Eksi |
|---|---|---|---|
| **A (seçildi)** | Tek araç, C + libbpf CO-RE, iç yapı `lib/` + CLI, kütüphane API'si sonra | Çekirdek `tools/` ve libbpf-tools ile aynı yöntem; tek binary; düşük yük | BPF yazmak zor, ilk sürüm daha geç |
| B | bpftrace betiklerini saran araç | Çok hızlı prototip | Çalışma anında bpftrace + LLVM gerekir, çekirdek ekibi kabul etmez |
| C | Önce kararlı kütüphane API'si (zlib gibi), sonra araç | "Kütüphane" hedefine doğrudan gider | Kullanıcısı olmayan API'yi tahminle tasarlamak; sonra bozmak gerekir |

Sahibi A'yı seçti. Gerekçe: çekirdeğe en yakın yol bu, kütüphane yolu da
iç ayrım sayesinde açık kalıyor.

## 7. Sahibin verdiği kararlar

- Alan: eBPF tabanlı izleme ve hata ayıklama.
- Dil: C.
- Arayüz: komut satırı + (ileride) kütüphane.
- İçerik: hem "sistem neden yavaş" teşhisi hem syscall profilcisi, düşük yükle.
- Öncelik: çekirdeğe girme ihtimalini en çok artıran yol.
- Yaklaşım: A.

## 8. Teknik tasarım

### 8.1 Dizin yapısı (öneri)

```
xbnch/
  Makefile
  LICENSES/            GPL-2.0, BSD-2-Clause metinleri
  README.md
  src/
    xbnch.c            ana giriş, alt komut yönlendirme
    cmd_syscalls.c
    cmd_why.c
    bpf/
      syscalls.bpf.c
      why.bpf.c
      common.bpf.h     paylaşılan BPF yardımcıları (histogram vb.)
    lib/               iç kütüphane (ileride libxbnch)
      hist.c/.h        log2 histogram hesap ve yazdırma
      syscall_names.c/.h  (üretilmiş) nr -> isim tablosu
      proc.c/.h        /proc okuma: PSI, /proc/<pid>/io, comm
      output.c/.h      metin + JSON çıktı
      verdict.c/.h     `why` hüküm mantığı
  tests/
    unit/              root gerektirmeyen testler
    integration/       root gerektiren BPF testleri
  bench/               yük ölçüm betikleri
  docs/
```

### 8.2 `xbnch syscalls`

**Kullanım:**
```
xbnch syscalls [-p PID | -a | -- COMMAND [ARGS...]] [-d SECONDS] [-i SECONDS]
               [-t] [--top N] [--hist SYSCALL] [--json]
```
- `-p PID`: bir süreci (tüm thread'leriyle) izle.
- `-- COMMAND`: komutu başlat, bitene kadar izle, sonucu yaz (strace -c gibi).
  Komut, BPF bağlandıktan sonra çalıştırılmalı ki ilk syscall'lar kaçmasın.
- `-a`: tüm sistem.
- `-d`: süre; `-i`: aralıklı rapor; `-t`: thread bazında ayır.
- `--hist read`: o syscall'ın log2 gecikme histogramını göster.
- Ctrl+C ile durdurulunca o ana kadarki sonucu yazar.

**Mekanizma:**
- `raw_tracepoint/sys_enter` ve `raw_tracepoint/sys_exit` (ya da
  `tp_btf`). Bunlar genel amaçlı en ucuz syscall bağlantı noktası.
- PID filtresi BPF içinde, global değişkenle (`const volatile`), ilk satırda
  yapılır, izlenmeyen süreçler için iş hemen biter.
- Giriş zamanı: `BPF_MAP_TYPE_HASH` (anahtar: tid) ya da task local storage
  (5.11+ varsa). Uygulayıcı karar verir. 5.8 desteği için hash geri dönüş olarak
  şart.
- İstatistik: syscall numarası başına per-CPU dizi
  (`BPF_MAP_TYPE_PERCPU_ARRAY`, anahtar: syscall nr): sayı, toplam ns, en
  büyük ns, hata sayısı ve 32 kovalık log2 histogram. Olay başına userspace'e
  veri akıtılmaz, userspace sadece süre sonunda ya da aralıkta map'i okur.
- `-t` modunda anahtar (tid, nr) olan bir hash map kullanılır, boyut sınırı
  belgelenir.
- Syscall isimleri: derleme zamanında çekirdek başlıklarından
  (`asm/unistd_64.h`) üretilen tablo. Bilinmeyen numaralar `syscall_<nr>`
  olarak gösterilir.

**Örnek çıktı:**
```
Tracing pid 4211 (postgres) for 10.0 s ... done.
SYSCALL          COUNT   ERRORS    TOTAL(ms)   AVG(us)   MAX(us)
pread64          48211        0      912.40     18.93    4102.1
futex            12004       31      805.11     67.07   30011.8
...
```

### 8.3 `xbnch why`

**Kullanım:**
```
xbnch why [-d SECONDS] [--top N] [--json]
```

**Toplanan veriler (hepsi süre sonunda okunan map'lerle):**

| Boyut | Kaynak | Ne ölçülür |
|---|---|---|
| CPU bekleme (mağdur) | `tp_btf/sched_wakeup`, `sched_wakeup_new`, `sched_switch` | Süreç başına çalışmaya hazır olup CPU bekleme süresi (runqueue latency) |
| CPU kullanımı (tüketen) | `sched_switch` | Süreç başına CPU'da geçen süre |
| Disk / D state bekleme (mağdur) | `sched_switch` (prev_state = TASK_UNINTERRUPTIBLE) + uyanma | Süreç başına kesintisiz uykuda geçen süre (genelde I/O) |
| Disk kullanımı (tüketen) | `/proc/<pid>/io` başlangıç ve bitiş farkı (`read_bytes`, `write_bytes`) | Süreç başına disk okuma/yazma baytı |
| Bellek baskısı (mağdur) | `vmscan/mm_vmscan_direct_reclaim_begin/end` | Süreç başına direct reclaim süresi |
| Sistem geneli | `/proc/pressure/{cpu,io,memory}` (PSI), `/proc/loadavg`, CPU sayısı | Baskının genel seviyesi, hükmü doğrulamak için |

**Hüküm mantığı (ilk sürüm, kural tabanlı):**
1. Her boyut için toplam bekleme süresi ve PSI `some avg10` değeri hesaplanır.
2. En baskın boyut seçilir. Bir boyut ancak hem kendi bekleme toplamı hem de
   PSI eşiği aşılırsa "darboğaz" sayılır (eşikler `verdict.c` içinde
   adlandırılmış sabitler, README'de belgeli).
3. O boyuttaki en büyük tüketen(ler) "muhtemel sebep" olarak gösterilir.
4. Hiçbir boyut eşiği aşmazsa: `No significant bottleneck found` + en yüksek
   sayılar.
5. Hüküm cümlesi her zaman alttaki tablolardaki sayılara dayanır.

**Örnek çıktı:**
```
Sampling for 10.0 s ... done.

VERDICT: CPU contention. 'make' (pid 4211) and children used 2.9 of 3 CPUs;
         14 tasks waited 31.2 s total for a CPU (PSI cpu some avg10=62%).

WAITING (victims)                 CPU-WAIT   IO-WAIT   RECLAIM
  postgres        pid 812          6.10 s    0.02 s    0.00 s
  nginx           pid 977          3.41 s    0.00 s    0.00 s
CONSUMING (likely causes)         CPU-TIME   DISK-RD   DISK-WR
  cc1             pid 4302         9.80 s    1.2 MB    0.4 MB
```

**Bilinen sınırlama:** D state her zaman disk I/O değildir (NFS, bazı kilitler
de olabilir). Çıktıda sütun adı `IO-WAIT` ama belgelerde "uninterruptible
wait" olarak açıklanır. Blok katmanı gecikme histogramı v0.2 adayı.

### 8.4 Ortak altyapı

- **Derleme:** `Makefile` (çekirdek `tools/` ve libbpf-tools gibi, CMake değil).
  Adımlar: `bpftool btf dump file /sys/kernel/btf/vmlinux format c > vmlinux.h`
  → `clang -g -O2 -target bpf` → `bpftool gen skeleton` → userspace
  derleme ve libbpf ile bağlama. `CC ?= cc`, clang ve gcc ile derlenebilir.
  CI ve BTF olmayan makineler için `vmlinux.h`'ı repoya koyma seçeneği.
- **Hata mesajları:** Yetki yok, BTF yok, çekirdek çok eski, map dolu gibi
  durumlar için tek satırlık, ne yapılacağını söyleyen mesajlar.
- **Sinyaller:** SIGINT/SIGTERM ile temiz kapanış ve kısmi sonuç.
- **Çıkış kodları:** 0 başarılı, 1 kullanım hatası, 2 ortam hatası
  (yetki/BTF), `-- COMMAND` modunda komutun kendi çıkış kodu da raporlanır.

## 9. Test ve doğrulama

- **Birim testleri** (`make test`, root gerektirmez): histogram matematiği,
  syscall isim tablosu, PSI ve `/proc` ayrıştırma, hüküm mantığı (sahte
  verilerle), JSON çıktı biçimi.
- **Entegrasyon testleri** (`make test-integration`, root gerekir, VDS'te):
  - `syscalls`: bilinen sayıda `getppid()` ve `nanosleep()` yapan küçük bir
    test programı. Sayılar birebir tutmalı, `nanosleep` süreleri beklenen
    değere yakın olmalı.
  - `why`: CPU sayısından fazla meşgul döngü başlatılır, hüküm "CPU" ve doğru
    süreci göstermeli. Bellek ve I/O senaryoları için de birer test (I/O
    testinde `O_DIRECT` ile önbellek atlanır).
- **Yük ölçümü** (`bench/`): G3'teki hedefler için baz, xbnch ve `strace -c`
  karşılaştırması, sonuçları README'ye yazılır.
- **CI** (GitHub Actions): derleme (clang ve gcc), birim testleri,
  `checkpatch.pl`. GitHub runner'larında BPF entegrasyon testlerinin
  çalıştırılıp çalıştırılmayacağına uygulayıcı karar verir.

## 10. Teslim sırası (öneri)

1. İskelet: Makefile, lisanslar, README, CI, boş `xbnch` binary'si.
2. `xbnch syscalls` (önce `-p` ve `-- COMMAND`, sonra `-a`, `-t`, `--hist`).
3. Yük ölçümü, G3 sağlanana kadar iyileştirme.
4. `xbnch why`.
5. `--json`, entegrasyon testleri, .deb paketi, v0.1.0 etiketi.

## 11. Uygulayıcıya bırakılanlar

- Giriş zamanı için hash map mi, task local storage mı.
- Komut satırı ayrıştırma (`getopt_long` beklenir).
- JSON üretimi (küçük elle yazılmış yazıcı ya da tek dosyalık gömülü kütüphane;
  lisansı GPL-2.0 OR BSD-2-Clause ile uyumlu olmalı).
- `why` hüküm eşiklerinin başlangıç değerleri (entegrasyon testleriyle
  ayarlanır).
- libbpf'in statik mi dinamik mi bağlanacağı (ikisi de Makefile seçeneği olabilir).
- Map boyut sınırları.

## 12. Uygulayıcı kontrolünden sonra verilen kararlar

Bu bölümdeki kararlar Claude'un kararıdır (sahibin değil). Sahibi okurken
itiraz edebilir.

1. **Yük hedefi:** G3 güncellendi. Kapı gerçekçi yük (%5) + `strace -c`'ye
   göre 10 kat. `getppid()` en kötü durumu ölçülür ve yayınlanır, kapı
   değildir. Varsayılan mekanizma raw tracepoint, histogram varsayılan açık.
   Ölçüm gösterirse belirli syscall'lar için `fentry` seçeneği v0.2'de
   değerlendirilir.
2. **Alt süreçler:** `-- COMMAND` modu varsayılan olarak alt süreçleri de
   izler (kullanıcı `make` profillediğinde bunu bekler). `-p PID` sadece o
   süreci izler, `-f` ile alt süreçler eklenir. Alt süreç takibi BPF
   içindeki bir tgid kümesiyle (`sched_process_fork` / `exit` ile
   güncellenen hash map) yapılır. Takip kapalıyken sıcak yolda tek bir
   global değişken karşılaştırması kalır. `why` süreç (tgid) bazında
   gruplar. Hükümde süreç ve ebeveyni gösterilir (ör. `'cc1' (pid 4302,
   parent 'make' pid 4211)`). Süreç ağacı toplamı v0.2.
3. **Bellek hükmünde "sebep":** v0.1'de bellek boyutu için tüketen sütunu
   **RSS artışı** (pencere başı/sonu, BPF task iterator ile) ve pencere
   sonundaki RSS'tir. Hüküm bunu "muhtemel sebep" değil "en çok bellek
   büyüten süreçler" diye ifade eder.
4. **Disk tüketimi BPF ile:** `/proc/<pid>/io` farkı yerine `task->ioac`
   (`read_bytes`, `write_bytes`) BPF içinde okunur: pencere başında ve
   sonunda BPF task iterator ile, pencere içinde ölen süreçler için de
   `sched_process_exit` anında. Böylece kısa ömürlü süreçler (`cc1`) ve
   root olmayan mod da kapsanır. Tablo 8.3'teki `/proc` satırı buna göre
   geçersizdir.
5. **Yukarı akış hedefi ve yapı:** Doğrudan çekirdek `tools/` ağacı da,
   bcc `libbpf-tools` da tek ikili + alt komut yapısına tam uymuyor ve
   libbpf-tools'ta `syscount`/`runqlat` zaten var. Bu yüzden v0.1 bağımsız
   bir proje olarak, `bpftool`'un GitHub aynası düzeninde kurulur: libbpf
   git submodule olarak gömülü (dağıtım paketine bağımlılık seçenek), Makefile
   ile derleme. JSON için `bpftool`'un `json_writer.c` dosyası kullanılır
   (lisansı `GPL-2.0-only OR BSD-2-Clause`, uyumlu). Yukarı akışa hangi
   parçanın (ör. `why` hüküm mantığı libbpf-tools'a yeni araç olarak)
   önerileceği kullanıcı kitlesi oluşunca kararlaştırılır.
6. **Root olmayan mod:** v0.1'de root zorunlu, `CAP_BPF`+`CAP_PERFMON` en
   iyi çaba ve belgelenir. `-- COMMAND` `sudo` ile çalıştırıldıysa komut
   `SUDO_UID`/`SUDO_GID` kullanıcısına düşürülerek çalıştırılır. `-u USER`
   ile açıkça seçilebilir.
7. **PSI yoksa:** `why` çalışır, hükmü sadece BPF verisine dayandırır,
   çıktıya `PSI unavailable: verdict based on BPF data only` notu düşer ve
   BPF bekleme eşikleri daha sıkı uygulanır.
8. **Çekirdek desteği:** Resmi en düşük sürüm 5.15. CI'da vmtest
   (QEMU içinde çekirdek) ile 5.15 ve 6.1 çekirdeklerinde yükleme ve temel
   testler, VDS'te 6.8. `sched_switch` imza farkı (5.18) ve task local
   storage gibi farklar CO-RE kontrolleriyle (`bpf_core_type_matches` vb.)
   ele alınır.
   - **Deneme sonucu (2026-12-02, sahibi onayladı):** Dağıtım çekirdekleri
     vmtest için uygun değil (9p modül olarak geliyor). Çekirdekler
     kernel.org kaynağından, BTF/BPF/PSI/9p yerleşik küçük bir yapılandırmayla
     Actions'ta derlenir ve önbelleğe alınır (ilk derleme 5.15 için 20 dk,
     6.1 için 24 dk). vmtest v0.18.0 ikilisi kullanılır. GitHub runner'larında
     KVM var, bir VM koşusu 10-15 sn sürer. Bilerek bozulmuş bir BPF programı
     VM koşusunu başarısız yapar. Tüm BPF programları 5.15.227 ve 6.1.193'te
     yüklenir ve `syscalls`/`why` çalışır.
   - **CI (release planı Görev 5):** `ci.yml` içindeki `kernel` ve `vmtest`
     işleri her push ve PR'da çalışır. Betikler `tests/vm/` altındadır.
     vmtest ikilisinin sha256'sı denetlenir. Yeni bir 5.15.x ya da 6.1.x
     için matristeki sürüm değiştirilir, önbellek anahtarı sürüme ve derleme
     betiğine bağlıdır.
9. **Commit imzası ve yapay zekâ beyanı (sahibin kararı):**
   - Yazar: `Mehmet Rıfat Özkal`. Commit'ler bu kimlikle atılır.
   - Çekirdeğin `Documentation/process/coding-assistants.rst` belgesine göre
     yapay zekâ **`Signed-off-by` eklemez**. Bu satırı sahibi kendisi ekler:
     kodu inceledikten sonra `git rebase --signoff <taban>` ya da tek commit
     için `git commit --amend -s --no-edit`. Yukarı akışa gidecek her commit
     imzalı olmalı.
   - Yapay zekâ yardımı her commit'te `Assisted-by: Claude Code` satırıyla
     beyan edilir. Yukarı akışa patch gönderirken
     `Documentation/process/generated-content.rst` uyarınca kapak mektubunda
     hangi kısımların araçla üretildiği ve nasıl test edildiği de yazılır.
10. **Yük kapısı güncellemesi (sahibin kararı, 2026-11-21):** İlk ölçümde
    `tar` (+%15,4) %5 kapısını geçemedi. Bileşen ölçümü (`bpf_stats`):
    tracepoint yolu syscall başına ~26 ns, izlenen bir syscall'ın BPF süresi
    task local storage ile ~230 ns. Saniyede ~580 bin kısa syscall yapan
    `tar` için kusursuz kodla bile alt sınır ~%8-9. Sahibi "2. tur
    iyileştirme + kapıyı güncelle" seçeneğini seçti: %5 kapısı tipik yükler
    için, syscall yoğun yükler ölçülüp yayınlanır, strace'e göre 10 kat şartı
    her yükte geçerli. Sadece sayım yapan `--count` modu gelecekte
    değerlendirilebilir.
11. **Çıktı yeri (sahibin onayı, 2026-11-21):** Komut modunda (`-- KOMUT`)
    tablo stderr'e yazılır, `strace -c`, `perf stat` ve `time` gibi; böylece
    komutun kendi stdout'u temiz kalır ve boruya verilebilir. `-p` ve `-a`
    modlarında tablo stdout'a gider. `-o DOSYA` her modda tabloyu dosyaya
    yazar; dosya close-on-exec açılır, izlenen komuta geçmez.
12. **`why` ölçüm yöntemi (Claude'un kararı, 2026-11-21, plan:
    `plans/2026-11-21-xbnch-why.md`):**
    - **CPU bekleme ve CPU zamanı sayaçtan okunur, olaydan değil.** Çekirdek
      her thread için `sched_info.run_delay` (CPU sırası bekleme) ve
      `se.sum_exec_runtime` (CPU zamanı) sayaçlarını zaten tutuyor. Pencere
      başında ve sonunda bir BPF task iterator bunları okur. Böylece 8.3'teki
      `sched_wakeup`/`sched_switch` ile kuyruk gecikmesi ölçmeye gerek kalmaz
      ve sıcak yolda maliyet olmaz. Ayrıca tek başına bir CPU'da hiç
      `sched_switch` yapmadan dönen meşgul döngü de doğru sayılır.
    - Disk baytları aynı iterator ile `ioac`'tan okunur (12.4 ile aynı).
      Pencere içinde ölen thread'ler `sched_process_exit` anında hesaplanır.
      Başlangıç görüntüsü olmayan ve pencereden önce başlamış thread'ler hiç
      sayılmaz (bütün ömrünü pencereye yazmamak için).
    - **Olay izleme sadece sayacı olmayan iki şey için:** kesintisiz uyku
      (`sched_switch` → `sched_wakeup`, `TASK_NOLOAD` olan boşta bekleyen
      çekirdek thread'leri hariç) ve bellek geri kazanma (direct reclaim'e ek
      olarak cgroup bellek sınırından gelen `memcg` reclaim de).
    - **RSS artışı `/proc/<pid>/statm`'den** okunur (12.3'ü değiştirir).
      Sebep: `mm->rss_stat` yapısı 6.2'de per-CPU sayaca çevrildi, iki
      düzeni CO-RE ile okumak kırılgan. Bedeli: pencere içinde doğup ölen
      süreçlerin RSS artışı görünmez.
    - **PSI `avg10` yerine `total=` farkı** kullanılır: pencerenin tam
      süresine ait yüzdeyi verir.
    - **Spike sonuçları (VDS, 6.8, 2026-11-22), hepsi doğrulandı:**
      - `iter/task` içinde `bpf_task_storage_get(..., F_CREATE)` çalışıyor;
        ikinci turda kayıt bulunuyor (266/266 thread).
      - Iterator'ın okuduğu `sum_exec_runtime` ve `run_delay`,
        `/proc/<pid>/schedstat` ile **birebir aynı**; `ioac.write_bytes`
        `/proc/<pid>/io` ile birebir aynı.
      - 3 CPU'da 4 meşgul süreç: süreç başına `run_delay` 3 sn'de 0,83 sn
        (beklenen ~%25). Aynı sürede tüm sistemde sadece 2745
        `sched_switch` oldu: tek başına dönen döngüler neredeyse hiç
        bağlam değiştirmiyor, sayaç yöntemi bu yüzden şart.
      - `sched_switch`'te `prev->__state`: O_DIRECT `dd` için 0x2
        (3 sn'de 22272 kez). Boşta bekleyen çekirdek thread'leri 0x402
        (`TASK_IDLE`) olarak görünüyor (11530 kez): `TASK_NOLOAD`
        hariç tutulmazsa her boş sistem "IO bekliyor" görünürdü. 0x102
        (`TASK_KILLABLE`) de görüldü; kural bunu doğru şekilde sayar.
      - `task->start_time` ile `bpf_ktime_get_ns()` aynı saat
        (CLOCK_MONOTONIC): fork'tan hemen önce alınan zamandan 132 µs
        sonra.
      - 64 MB sınırlı cgroup'ta 256 MB dokunan süreç: `memcg` reclaim
        olayları geliyor (4 sn'de 1866), süreç 0,91 sn reclaim'de kaldı,
        sistem PSI memory ~%16. `direct` reclaim hiç gelmedi: cgroup
        sınırı varken sadece `memcg` olayları geliyor, ikisini de izlemek
        şart.
      - **Plan değişikliği:** reclaim bekleme yükü 0,23 idi, CPU/IO için
        konan 0,5 eşiğinin altında. Bellek için ayrı eşik 0,1. Swap-in
        de disk okuması ve kesintisiz uyku üretiyor (634 MB `read_bytes`),
        bu yüzden Görev 7 bellek senaryosunun "I/O" değil "bellek" hükmü
        aldığını ayrıca test eder.
    - **Uygulama sırasında değişenler (2026-11-27, Görev 5-7; sahibi
      sonradan onayladı, 2026-11-27):**
      - Bellek hükmünde reclaim'de en çok takılan süreç her zaman adıyla
        yazılır. RSS büyümesi sadece 64 MiB ve üstündeyse eklenir. Sebep:
        cgroup sınırındaki süreç büyüyemiyor, ilk kural 1,5 MiB büyüyen
        bir kabuğu suçladı (anti-hedef: yanlış suçlama).
      - Swap yaparken PSI io, PSI memory'yi geçebiliyor (64 MiB cgroup'ta
        512 MiB: io %41-45, memory %18-21). Bellek de eşiği geçmişse ve
        en çok IO bekleyen süreç reclaim'de de takılıyorsa hüküm bellek.
      - Süreç adı ve ebeveyni hesap anında yenilenir: pencere içinde
        `exec` yapan süreç eski adıyla görünüyordu.
      - Tek bir süreçle bellek PSI'ı test VM'inde %10-24, eşiğe yakın; bu
        yüzden bellek entegrasyon testi en fazla 3 deneme yapar. Kurallar
        birim testleriyle kesin olarak test edilir.
