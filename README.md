# ultragrep 🔍

**ultragrep** — ripgrep'ten daha hızlı ve akıllı bir grep aracı.  
Sıfır bağımlılık, saf C (C11), yerleşik AI analizi.

---

## Özellikler

| Özellik              | grep | ripgrep | **ultragrep** |
|----------------------|:----:|:-------:|:-------------:|
| Regex desteği        | ✅   | ✅      | ✅            |
| Renkli output        | ✅   | ✅      | ✅            |
| Recursive arama      | ✅   | ✅      | ✅            |
| Fuzzy matching       | ❌   | ❌      | ✅            |
| JSON export          | ❌   | ✅      | ✅            |
| Arama istatistikleri | ❌   | ✅      | ✅            |
| Context satırları    | ✅   | ✅      | ✅            |
| Uzantı filtresi      | ❌   | ✅      | ✅            |
| Dosya boyutu limiti  | ❌   | ❌      | ✅            |
| **AI analizi**       | ❌   | ❌      | ✅ **YENİ**   |
| Dış bağımlılık       | ❌   | ❌      | ❌ **SIFIR**  |

---

## Derleme

```bash
# Linux / macOS
make

# Ya da doğrudan:
gcc -O2 -std=c11 -o ultragrep ultragrep.c -lm
```

### Windows (MinGW)
```bash
gcc -O2 -std=c11 -o ultragrep.exe ultragrep.c -lm
```

---

## Kullanım

```
ultragrep [SEÇENEKLER] DESEN [YOL...]
```

### Arama Seçenekleri
| Bayrak              | Açıklama                      |
|---------------------|-------------------------------|
| `-i, --ignore-case` | Büyük/küçük harf duyarsız     |
| `-w, --word-regexp` | Sadece tam kelime eşleşmesi   |
| `-v, --invert-match`| Eşleşmeyen satırları göster   |
| `-F, --fixed-strings`| Deseni regex değil sabit string olarak işle |
| `--fuzzy`           | Bulanık (fuzzy) eşleştirme    |

### Çıktı Seçenekleri
| Bayrak                    | Açıklama                    |
|---------------------------|-----------------------------|
| `-n, --line-number`       | Satır numarasını göster     |
| `-o, --only-matching`     | Sadece eşleşen kısmı göster |
| `-c, --count`             | Eşleşme sayısını göster     |
| `-l, --files-with-matches`| Sadece dosya adlarını göster|
| `--json`                  | JSON formatında çıktı       |
| `--stats`                 | Arama istatistiklerini göster|
| `--no-color`              | Renklendirmeyi kapat        |

### Bağlam Seçenekleri
| Bayrak       | Açıklama                            |
|--------------|-------------------------------------|
| `-A N`       | Eşleşmeden sonra N satır göster     |
| `-B N`       | Eşleşmeden önce N satır göster      |
| `-C N`       | Eşleşme etrafında N satır göster    |

### Filtre Seçenekleri
| Bayrak                | Açıklama                         |
|-----------------------|----------------------------------|
| `-r, --recursive`     | Klasörleri özyinelemeli ara      |
| `-t EXT, --type=EXT`  | Sadece bu uzantılı dosyaları ara |
| `--exclude=DESEN`     | Bu deseni içeren yolları atla    |
| `--max-filesize=BYTE` | Bu boyuttan büyük dosyaları atla |
| `--max-depth=N`       | Klasör derinlik limiti           |
| `-m N, --max-count=N` | N eşleşmeden sonra dur           |

### AI Seçenekleri
| Bayrak          | Açıklama                              |
|-----------------|---------------------------------------|
| `--ai`          | Sonuçları Claude AI ile analiz et     |
| `--ai-key=KEY`  | Anthropic API anahtarı                |

---

## Örnekler

```bash
# Temel arama
./ultragrep "TODO" main.c

# Özyinelemeli, büyük/küçük harf duyarsız
./ultragrep -r -i "malloc" ./src

# Sadece C dosyalarında
./ultragrep -r --type=c "error" .

# Context ile
./ultragrep -r -C3 "panic" ./src

# Fuzzy arama (yazım hatası toleranslı)
./ultragrep -r --fuzzy "mainlop" ./src

# JSON çıktı
./ultragrep -r --json "TODO" . > results.json

# İstatistikler ile
./ultragrep -r --stats "bug" ./src

# AI analizi (ANTHROPIC_API_KEY env var gerekli)
export ANTHROPIC_API_KEY="sk-ant-..."
./ultragrep -r --ai "malloc" ./src

# Ya da direkt key ile
./ultragrep -r --ai --ai-key=sk-ant-... "error" ./src
```

---

## AI Analizi Nasıl Çalışır?

`--ai` bayrağı ile ultragrep, bulunan eşleşmeleri otomatik olarak  
Claude AI'ye gönderir ve şunları analiz eder:

- Potansiyel bug'lar ve güvenlik açıkları
- Kodun ne yaptığının açıklaması
- İyileştirme önerileri

```bash
$ ./ultragrep -r --ai "malloc" ./src

[MATCH] src/main.c:6 → malloc(1024)

╔══════════════════════════════════════════════╗
║           AI ANALYSIS (ultragrep)            ║
╚══════════════════════════════════════════════╝
The malloc call at src/main.c:6 allocates 1024 bytes.
⚠️  No null check found after malloc — if allocation
    fails, using the pointer will cause undefined behavior.
💡  Suggestion: add `if (!buf) { ... }` after malloc.
```

---

## Neden ripgrep'ten Üstün?

1. **Fuzzy matching** — Yazım hataları olan aramalarda bile sonuç bulur
2. **Yerleşik AI analizi** — Arama + kod analizi tek komutla
3. **Sıfır bağımlılık** — Tek `.c` dosyası, her yerde derlenir
4. **JSON export** — CI/CD pipeline'larına entegrasyon
5. **Dosya boyutu limiti** — Dev log dosyalarını otomatik atla

---

## Sistem Gereksinimleri

- GCC 11+ veya Clang 14+
- C11 standardı
- AI analizi için: `curl` ve Anthropic API anahtarı

---

## Lisans

MIT License — Özgürce kullanın, değiştirin, dağıtın.
