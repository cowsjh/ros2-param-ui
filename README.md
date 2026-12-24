# param_ui

ROS 2 파라미터를 슬라이더·토글·드롭다운으로 바꾸는 Qt6 데스크톱 앱 (ROS 2 Lyrical).

- **Runtime**: 실행 중인 node의 파라미터를 고치고 `Set param`으로 한꺼번에 보낸다. 누르기 전에는 node 값이 바뀌지 않는다. 파란 줄은 아직 안 보낸 값, 노란 줄은 시작 값과 달라진 값이다. domain과 discovery 설정은 앱을 연 셸의 것을 쓴다.
- **YAML**: 레포의 yaml 파일을 고친다. 값의 글자만 바꾸고 주석과 서식은 그대로 둔다. `Save running values…`는 node에서 맞춘 값을 파일로 옮긴다. Repo, Build, Log, Settings도 이 화면에만 있다.
- **Repo**: 폴더 경로 또는 `host:경로`(ssh 키 필요). `Tab`으로 완성한다.
- **목록**: Runtime은 node별, YAML은 파일별로 묶는다. `Favorites`나 `Changed`를 누르면 목록에도 해당 값이 있는 node만 남는다. 우클릭하면 파일을 VS Code나 터미널에서 연다.
- **Explore**: topic, node, service, action, package를 고르면 서로 이어진 링크로 interface와 field까지 따라간다. field는 이 PC에 설치된 package에서 읽는다. topic을 고르면 Hz를 재고 메시지를 한 번 받아 값을 보인다. topic 이름이나 field를 누르면 다시 받는다.
- **그래프**: Explore의 topic 화면에서 숫자 field를 우클릭하고 `Plot`을 누른다. 최대 6개를 한 축에 겹쳐 본다.
- **호출·발행**: Explore에서 service나 topic을 고르고 오른쪽 위 `Call…`, `Publish…`를 누른다. YAML로 쓰고, 보내기 전에 한 번 묻는다.
- **TF**: Explore의 `TF`. 끊긴 tree와 2초 넘게 갱신이 없는 frame을 빨갛게 표시한다.
- **Nav2**: 상단의 `Nav2 …`를 누르면 node별 상태와 마지막 error가 나온다. `Restart Nav2`는 launch를 다시 하지 않고 재시작한다.
- **비교**: Preset 목록의 `Compare…`. 실행 값, YAML, 마지막 commit, preset 중 둘을 골라 다른 값만 본다.
- **로봇 상태**: Repo가 `host:경로`이면 disk, 온도(마우스를 올리면 CPU, 메모리)를 10초마다 ssh로 읽는다. disk 90 %, 80 °C부터 빨갛게 표시한다.
- **Preset**: `Default`는 마지막 git 커밋의 yaml 값이다(launch 파일이 정한 값은 시작 값). 즐겨찾기와 바꾼 값을 묶어 따로 저장할 수 있다. 저장한 preset을 고르면 그 전에 고치던 값은 버리고 preset 값만 남긴다. 그 뒤에 값을 고치면 이름 옆에 `(edited)`가 붙고, `Update <이름>`으로 그 preset에 담는다. commit 안 한 값을 commit 값으로 되돌려 저장하려 하면 경고한다.
- **크기**: `Ctrl` `+`, `Ctrl` `-`로 글자와 화면을 10 %씩(70–200 %) 바꾸고 `Ctrl` `0`으로 되돌린다. 다음 실행에도 유지된다.
- **Build**: `src`와 install의 yaml이 다른 패키지만 `colcon build`한다. install의 파일은 직접 고치지 않는다. 진행 중에는 아래에 초록 bar와 경과 시간이, 끝나면 결과가 색으로 나온다. 할 것이 없으면 `No build needed`라고 알린다.

## 실행

```bash
param-ui              # 이 셸의 domain
param-ui 77           # domain 77
param-ui pa09         # 로봇 pa09. domain과 실행 중인 레포는 ssh로 찾는다
param-ui pa09 8       # 로봇과 domain을 직접 지정
```

alias: `alias param-ui='~/git/ros2-param-ui/param-ui'`

## 빌드

```bash
source /opt/ros/lyrical/setup.bash
cmake -S . -B build && cmake --build build -j8
ctest --test-dir build -j8 --output-on-failure
```

화면 배치는 `ui/*.ui`(Qt Designer), 색은 `resources/style.qss`에서 고친다.

![Runtime](docs/runtime.png)
