# param_ui

실행 중인 ROS 2 node의 파라미터와 yaml 파일을 슬라이더·토글·드롭다운으로 고치는 Qt6 데스크톱 앱.

## 할 수 있는 것

```text
param-ui
├─ Runtime (실행 중인 node)
│  └─ node 선택 → 값 변경 → Set param
├─ YAML (레포의 파일)
│  ├─ 파일 선택 → 값 변경 → Save to YAML → Build
│  └─ Save running values… → 저장할 값 선택 → Save
├─ Preset
│  ├─ 값 변경 → Save as preset… → 다시 선택해 불러오기
│  └─ Compare… → 둘 선택 → 다른 값만 확인
├─ Explore
│  ├─ Topics → 값·Hz 확인 → Publish…
│  │         └→ 숫자 field 우클릭 → Plot
│  ├─ Services → Request·Response 확인 → Call…
│  ├─ Actions → Goal·Result·Feedback 확인 → Send goal…
│  ├─ Nodes → topic, service, action 연결 확인
│  ├─ Packages → interface 확인
│  └─ TF → tree, 위치, 끊긴 곳 확인
└─ Nav2 → node 상태, 마지막 error 확인 → Restart Nav2 / Stop Nav2
```

## 설치

Ubuntu, ROS 2 Lyrical이 필요하다.

```bash
git clone https://github.com/cowsjh/ros2-param-ui.git ~/git/ros2-param-ui
cd ~/git/ros2-param-ui
source /opt/ros/lyrical/setup.bash
rosdep install --from-paths . --ignore-src -y
cmake -S . -B build && cmake --build build -j8
echo "alias param-ui='~/git/ros2-param-ui/param-ui'" >> ~/.bashrc && source ~/.bashrc
```

## 실행

```bash
param-ui              # 이 셸의 domain
param-ui 77           # domain 77
param-ui pa09         # 로봇 pa09. domain과 레포는 ssh로 찾는다
param-ui pa09 8       # 로봇과 domain을 직접 지정
```

로봇 이름으로 열려면 같은 네트워크에 있고 ssh 키가 등록되어 있어야 한다.

## 사용법

### 실행 중인 값 바꾸기 (Runtime)

1. 목록에서 node를 고르고 값을 바꾼다. 아직 안 보낸 값은 파란 줄이 된다.
2. `Set param`을 누른다. 이때 node에 한꺼번에 적용된다.
3. 시작 값과 달라진 값은 노란 줄로 남는다.

![값을 바꾸고 Set param을 누르기 전](docs/edited.png)

### 파일에 저장하기 (YAML)

1. Repo에 폴더 경로나 `host:경로`를 넣는다. `Tab`으로 완성한다.
2. 값을 고치고 `Save to YAML`을 누른다. 주석과 서식은 유지된다.
3. `Build`를 누른다. yaml이 바뀐 패키지만 `colcon build`한다. 끝나면 node를 다시 시작한다.

![YAML 화면](docs/yaml.png)

Runtime에서 맞춘 값을 옮길 때는 `Save running values…`를 누르고 저장할 값만 체크한다.

![저장할 값 선택](docs/save.png)

### Preset

- 저장: 값을 바꾸거나 즐겨찾기(☆)를 고른 뒤 Preset 목록에서 `Save as preset…`
- 되돌리기: `Default`를 고른다. 마지막 git commit의 yaml 값이다.
- 비교: `Compare…`에서 실행 값, YAML, commit, preset 중 둘을 고른다.

### topic 확인하고 발행하기 (Explore)

1. `Explore` → `Topics`에서 topic을 고른다. Hz와 받은 메시지 값이 나온다.
2. 최신 값을 다시 받으려면 topic 이름이나 field를 누른다.
3. 오른쪽 위 `Publish…`를 누르고 YAML로 값을 써서 보낸다.

![topic 값과 Hz](docs/echo.png)

### service 호출, action goal 전송

`Services`나 `Actions`에서 하나를 고르고 `Call…` 또는 `Send goal…`을 누른다. 위 칸에 요청을 YAML로 쓰면 아래 칸에 응답이 나온다. 보내기 전에 한 번 확인을 묻는다.

![service 호출과 응답](docs/send.png)

### 그래프

topic 화면에서 숫자 field를 우클릭하고 `Plot`을 누른다. 최대 6개를 겹쳐 본다.

![Plot](docs/plot.png)

### TF

`Explore` → `TF`에서 frame을 고른다. parent, 위치, 갱신 Hz가 나오고 끊긴 tree는 빨갛게 표시된다.

![TF tree](docs/tf.png)

### Nav2

상단의 `Nav2 …`를 누르면 node별 상태와 마지막 error, 시작을 막는 원인이 나온다. `Restart Nav2`는 launch를 다시 하지 않고 재시작한다. 진행 중인 goal은 취소된다.

![Nav2 상태](docs/nav.png)

### 단축 기능

- 목록에서 우클릭: 파일을 VS Code나 터미널에서 열기
- `Ctrl` `+`, `Ctrl` `-`, `Ctrl` `0`: 확대, 축소, 되돌리기

## 개발

```bash
ctest --test-dir build -j8 --output-on-failure
```

화면 배치는 `ui/*.ui`(Qt Designer), 색은 `resources/style.qss`에서 고친다.
