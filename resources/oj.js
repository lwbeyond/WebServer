var state = {
  user: localStorage.getItem('miniOjUser') || '',
  authMode: location.hash === '#register' ? 'register' : 'login',
  problems: [],
  currentProblem: null
};

var el = {
  sessionText: document.getElementById('sessionText'),
  logoutBtn: document.getElementById('logoutBtn'),
  loginTab: document.getElementById('loginTab'),
  registerTab: document.getElementById('registerTab'),
  authForm: document.getElementById('authForm'),
  authUsername: document.getElementById('authUsername'),
  authPassword: document.getElementById('authPassword'),
  authSubmit: document.getElementById('authSubmit'),
  authMessage: document.getElementById('authMessage'),
  problemCount: document.getElementById('problemCount'),
  problemList: document.getElementById('problemList'),
  problemTitle: document.getElementById('problemTitle'),
  problemId: document.getElementById('problemId'),
  problemDesc: document.getElementById('problemDesc'),
  inputExample: document.getElementById('inputExample'),
  outputExample: document.getElementById('outputExample'),
  submitUser: document.getElementById('submitUser'),
  codeEditor: document.getElementById('codeEditor'),
  resetCodeBtn: document.getElementById('resetCodeBtn'),
  submitBtn: document.getElementById('submitBtn'),
  judgeResult: document.getElementById('judgeResult')
};

function defaultCode(problemId) {
  if (String(problemId) === '1') {
    return '#include <iostream>\n'
      + 'using namespace std;\n\n'
      + 'int main() {\n'
      + '    cout << "Hello World" << "\\n";\n'
      + '    return 0;\n'
      + '}\n';
  }
  return '#include <iostream>\n'
    + 'using namespace std;\n\n'
    + 'int main() {\n'
    + '    long long a = 0, b = 0;\n'
    + '    cin >> a >> b;\n'
    + '    cout << (a + b) << "\\n";\n'
    + '    return 0;\n'
    + '}\n';
}

function setMessage(target, text, ok) {
  target.textContent = text || '';
  target.style.color = ok ? '#0f8a5f' : '#c2413a';
}

function setResult(text, kind) {
  el.judgeResult.textContent = text;
  el.judgeResult.className = 'result ' + kind;
}

function apiPost(path, data) {
  var payload = new URLSearchParams();
  Object.keys(data).forEach(function (key) {
    payload.append(key, data[key]);
  });
  return fetch(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: payload.toString()
  }).then(function (res) {
    return res.json().then(function (body) {
      body.httpStatus = res.status;
      return body;
    });
  });
}

function renderSession() {
  if (state.user) {
    el.sessionText.textContent = '当前用户：' + state.user;
    el.submitUser.textContent = state.user;
    el.submitBtn.disabled = false;
    el.logoutBtn.style.display = '';
  } else {
    el.sessionText.textContent = '未登录';
    el.submitUser.textContent = '请先登录';
    el.submitBtn.disabled = true;
    el.logoutBtn.style.display = 'none';
  }
}

function setAuthMode(mode) {
  state.authMode = mode;
  el.loginTab.classList.toggle('active', mode === 'login');
  el.registerTab.classList.toggle('active', mode === 'register');
  el.authSubmit.textContent = mode === 'login' ? '登录' : '注册';
  el.authPassword.autocomplete = mode === 'login' ? 'current-password' : 'new-password';
  setMessage(el.authMessage, '', true);
}

function renderProblems() {
  el.problemList.innerHTML = '';
  el.problemCount.textContent = state.problems.length + ' 题';
  state.problems.forEach(function (problem) {
    var item = document.createElement('button');
    item.type = 'button';
    item.className = 'problem-item';
    if (state.currentProblem && state.currentProblem.id === problem.id) {
      item.classList.add('active');
    }
    item.innerHTML = '<span>' + problem.id + '. ' + problem.title + '</span><span class="badge">C++</span>';
    item.addEventListener('click', function () {
      loadProblem(problem.id);
    });
    el.problemList.appendChild(item);
  });
}

function renderProblem(detail) {
  state.currentProblem = detail;
  el.problemTitle.textContent = detail.title || '未命名题目';
  el.problemId.textContent = '#' + detail.id;
  el.problemDesc.textContent = detail.description || '';
  el.inputExample.textContent = detail.input_example || '(无输入)';
  el.outputExample.textContent = detail.output_example || '';
  el.codeEditor.value = defaultCode(detail.id);
  setResult('等待提交', 'idle');
  renderProblems();
}

function loadProblems() {
  fetch('/api/problems')
    .then(function (res) { return res.json(); })
    .then(function (data) {
      state.problems = data.items || [];
      renderProblems();
      if (state.problems.length > 0) {
        loadProblem(state.problems[0].id);
      } else {
        el.problemCount.textContent = '0 题';
      }
    })
    .catch(function () {
      el.problemCount.textContent = '加载失败';
    });
}

function loadProblem(id) {
  fetch('/api/problem?id=' + encodeURIComponent(id))
    .then(function (res) { return res.json(); })
    .then(renderProblem)
    .catch(function () {
      el.problemTitle.textContent = '题目加载失败';
    });
}

el.loginTab.addEventListener('click', function () {
  setAuthMode('login');
});

el.registerTab.addEventListener('click', function () {
  setAuthMode('register');
});

el.logoutBtn.addEventListener('click', function () {
  state.user = '';
  localStorage.removeItem('miniOjUser');
  renderSession();
});

el.authForm.addEventListener('submit', function (event) {
  event.preventDefault();
  el.authSubmit.disabled = true;
  var username = el.authUsername.value.trim();
  var password = el.authPassword.value;
  apiPost('/api/' + state.authMode, { username: username, password: password })
    .then(function (data) {
      if (data.status === 'OK') {
        state.user = data.username || username;
        localStorage.setItem('miniOjUser', state.user);
        renderSession();
        setMessage(el.authMessage, state.authMode === 'login' ? '登录成功' : '注册成功', true);
      } else {
        setMessage(el.authMessage, data.detail || data.status || '操作失败', false);
      }
    })
    .catch(function () {
      setMessage(el.authMessage, '服务暂不可用', false);
    })
    .finally(function () {
      el.authSubmit.disabled = false;
    });
});

el.resetCodeBtn.addEventListener('click', function () {
  if (state.currentProblem) {
    el.codeEditor.value = defaultCode(state.currentProblem.id);
  }
});

el.submitBtn.addEventListener('click', function () {
  if (!state.user) {
    setResult('请先登录', 'bad');
    return;
  }
  if (!state.currentProblem) {
    setResult('请选择题目', 'bad');
    return;
  }
  setResult('评测中', 'wait');
  el.submitBtn.disabled = true;
  apiPost('/api/submit', {
    username: state.user,
    problem_id: state.currentProblem.id,
    code: el.codeEditor.value
  }).then(function (data) {
    if (data.status === 'AC') {
      setResult('AC - ' + data.detail, 'ok');
    } else {
      setResult(data.status + ' - ' + data.detail, 'bad');
    }
  }).catch(function () {
    setResult('提交失败', 'bad');
  }).finally(function () {
    el.submitBtn.disabled = !state.user;
  });
});

setAuthMode(state.authMode);
if (!el.authUsername.value) {
  el.authUsername.value = 'demo';
}
if (!el.authPassword.value) {
  el.authPassword.value = 'demo';
}
renderSession();
loadProblems();
