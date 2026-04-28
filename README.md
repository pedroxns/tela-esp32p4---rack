# Homelab Monitor — Guition JC-ESP32P4-M3-DEV

Monitor para homelab com Wi-Fi + MQTT, recebendo mensagens do Home Assistant e exibindo na tela via MIPI-DSI + LVGL.

---

## Hardware

| Componente | Descrição |
|---|---|
| CPU | ESP32-P4 (dual-core RISC-V @ 400 MHz) |
| Wi-Fi / BT | ESP32-C6 (coprocessador via SDIO) |
| PSRAM | 32 MB (Octal) |
| Flash | 16 MB |
| Display | MIPI-DSI 2-lane (conecte seu display na porta DSI) |
| Backlight | GPIO 26 (PWM via LEDC) |
| Reset LCD | GPIO 27 |

---

## Pré-requisitos

- **ESP-IDF v5.3 ou superior** instalado e no PATH
- **VS Code** com extensão **ESP-IDF** (Espressif IDF) instalada
- Python 3.8+
- Driver USB para a porta **USB-C Debug/JTAG** da placa

### Instalar ESP-IDF (se ainda não tiver)

```bash
# Linux / macOS
mkdir -p ~/esp && cd ~/esp
git clone --recursive https://github.com/espressif/esp-idf.git
cd esp-idf
git checkout v5.3
./install.sh esp32p4
. ./export.sh
```

No Windows use o instalador oficial: https://docs.espressif.com/projects/esp-idf/en/latest/esp32p4/get-started/

---

## Configuração do projeto

### 1. Clone / copie o projeto

```bash
cd ~/esp
# Cole a pasta homelab-monitor aqui
cd homelab-monitor
```

### 2. Defina o target

```bash
idf.py set-target esp32p4
```

### 3. Configure suas credenciais

```bash
idf.py menuconfig
```

Navegue até **"Homelab Monitor Configuration"** e preencha:

- **Wi-Fi SSID** — nome da sua rede
- **Wi-Fi Password** — senha da rede
- **MQTT Broker URI** — ex: `mqtt://192.168.1.100:1883`
- **MQTT Username / Password** — se o broker exigir
- **Display Width / Height** — resolução do display conectado (padrão 800x480)
- **MQTT Topics** — tópicos para mensagens e alertas

> **Atenção:** Se preferir editar direto, abra `sdkconfig.defaults`, substitua os valores e rode `idf.py reconfigure`.

### 4. Build

```bash
idf.py build
```

A primeira build baixa o LVGL automaticamente via IDF Component Manager. Pode demorar alguns minutos.

### 5. Flash

Conecte a placa pela porta **USB-C UART/JTAG** (a marcada como "Debug" ou "JTAG" na silk):

```bash
idf.py -p /dev/ttyACM0 flash monitor
# Windows: idf.py -p COM3 flash monitor
```

> **Dica:** Se o monitor travar no boot, pressione o botão **RESET** da placa.

---

## Adaptando o timing do display

O arquivo `display.c` usa timing padrão para 800×480. Se o seu display for diferente, ajuste a struct `dpi_clock_freq_mhz` e `video_timing` em `display_init()`:

```c
.dpi_clock_freq_mhz = 60,       // clock pixel em MHz
.video_timing = {
    .h_size            = 800,    // largura ativa
    .v_size            = 480,    // altura ativa
    .hsync_back_porch  = 88,
    .hsync_pulse_width = 48,
    .hsync_front_porch = 40,
    .vsync_back_porch  = 33,
    .vsync_pulse_width = 3,
    .vsync_front_porch = 13,
},
```

Consulte o datasheet do seu painel DSI para os valores corretos.

---

## Integração com Home Assistant

### Enviar mensagem normal (automação YAML)

```yaml
service: mqtt.publish
data:
  topic: homelab/monitor/message
  payload: "Backup do NAS concluído ✓"
```

### Enviar alerta (destaque amarelo)

```yaml
service: mqtt.publish
data:
  topic: homelab/monitor/alert
  payload: "⚠️ CPU do servidor acima de 90%!"
```

### Monitorar status do monitor

O dispositivo publica automaticamente em `homelab/monitor/status`:
- `online` — quando conectado ao broker
- `offline` — Last Will, publicado pelo broker se a conexão cair

Sensor no `configuration.yaml`:

```yaml
mqtt:
  sensor:
    - name: "Homelab Monitor"
      state_topic: "homelab/monitor/status"
      icon: mdi:monitor
```

---

## Estrutura do projeto

```
homelab-monitor/
├── CMakeLists.txt              # Build principal
├── sdkconfig.defaults          # Configurações padrão
├── README.md
└── main/
    ├── CMakeLists.txt          # Componente main
    ├── idf_component.yml       # Dependência LVGL (auto-download)
    ├── Kconfig.projbuild       # Opções do menuconfig
    ├── app_config.h            # Configuração centralizada
    ├── main.c                  # Ponto de entrada
    ├── display.h / display.c   # MIPI-DSI + LVGL + UI
    ├── wifi_manager.h / .c     # Wi-Fi via C6 coprocessor
    └── mqtt_manager.h / .c     # Cliente MQTT
```

---

## Expandindo o projeto

### Adicionar novos tópicos MQTT

Em `mqtt_manager.c`, dentro de `MQTT_EVENT_CONNECTED`, adicione:

```c
esp_mqtt_client_subscribe(s_client, "homelab/monitor/temperatura", 1);
```

E no `MQTT_EVENT_DATA`, trate o novo tópico:

```c
} else if (strncmp(topic, "homelab/monitor/temperatura", 27) == 0) {
    // ex: atualizar um widget de temperatura
}
```

### Adicionar widgets LVGL

Em `display.c` → `ui_build()`, adicione novos `lv_obj_t` após a criação da barra e do msg_box. Toda a biblioteca LVGL 9.x está disponível.

### Adicionar toque (touch)

A placa tem conector FPC de 6 pinos para touch I2C. Adicione o driver do touchpad (ex: GT911 ou FT5x06) e registre como `lv_indev_t` no LVGL.

---

## Solução de problemas

| Sintoma | Causa provável | Solução |
|---|---|---|
| Tela branca / sem imagem | Timing DSI errado | Ajuste `video_timing` no `display.c` |
| Tela preta | Backlight GPIO errado | Verifique `BACKLIGHT_GPIO` no menuconfig |
| Wi-Fi não conecta | Credenciais erradas | Revise no menuconfig ou sdkconfig.defaults |
| MQTT não conecta | IP/porta errados | Verifique `MQTT_BROKER_URI` e firewall |
| Build falha: "LVGL not found" | IDF Component Manager offline | Rode `idf.py update-dependencies` |
| Flash falha: porta não encontrada | Driver USB ausente | Instale driver CP210x ou CH343 |

---

## Licença

MIT — use, modifique e distribua livremente.

---

## Após corrigir erros de build — limpar e reconfigurar

Se você já tem um `sdkconfig` gerado anteriormente, **delete-o** e reconfigure do zero:

```powershell
# Na pasta do projeto:
Remove-Item sdkconfig -ErrorAction SilentlyContinue
idf.py set-target esp32p4
idf.py build
```

Isso garante que o `sdkconfig.defaults` seja aplicado limpo, sem conflito com valores antigos.
