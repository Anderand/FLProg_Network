import argparse, collections, json, os, pathlib, socket, subprocess, sys, tempfile, threading, time
if os.environ.get("FLPROG_PAHO_DIR"):
    sys.path.insert(0, os.environ["FLPROG_PAHO_DIR"])
import paho.mqtt.client as mqtt

ROOT = pathlib.Path(__file__).resolve().parent
LIB = ROOT.parent / 'FLProg_Network'
VSVARS = pathlib.Path(r'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat')
CL = pathlib.Path(r'C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Tools\MSVC\14.51.36231\bin\Hostx64\x64\cl.exe')
USER, PASSWORD = 'panel-user', 'panel-pass'
HOST = '127.0.0.1'

def log(path, event, **fields):
    row = {'ts': round(time.time(), 3), 'event': event, **fields}
    with open(path, 'a', encoding='utf-8') as f: f.write(json.dumps(row, ensure_ascii=False) + '\n')
    print(json.dumps(row, ensure_ascii=False), flush=True)

def build_fixture(log_path, profile):
    exe = ROOT / 'broker_fixture.exe'
    batch = ROOT / 'build_fixture.cmd'
    obj = ROOT / 'broker_fixture.obj'
    profile_define='/DMQTT_PROFILE_COMPACT' if profile=='compact' else ('/DMQTT_PROFILE_INFLIGHT_2' if profile=='inflight2' else '')
    batch.write_text('\r\n'.join([
        '@echo off', f'call "{VSVARS}" >nul', 'if errorlevel 1 exit /b 1',
        f'"{CL}" /nologo /EHsc /std:c++17 /utf-8 {profile_define} "{ROOT / "broker_fixture.cpp"}" /Fo:"{obj}" /Fe:"{exe}" /link Ws2_32.lib',
        'if errorlevel 1 exit /b 1', ''
    ]), encoding='utf-8')
    result = subprocess.run(['cmd.exe', '/d', '/c', str(batch)], cwd=ROOT, capture_output=True, text=True, timeout=60)
    if result.returncode: raise RuntimeError(f'fixture build failed rc={result.returncode}\n{result.stdout}\n{result.stderr}')
    log(log_path, 'fixture_build', exe=str(exe), compiler=str(CL), status='ok')
    return exe

def free_port():
    s = socket.socket(); s.bind((HOST, 0)); port = s.getsockname()[1]; s.close(); return port

def new_client(cid, errors, username=USER, password=PASSWORD, manual_ack=False):
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=cid, protocol=mqtt.MQTTv311, manual_ack=manual_ack)
    c.username_pw_set(username, password)
    def on_disconnect(client, userdata, disconnect_flags, reason_code, properties):
        if getattr(reason_code, 'value', 0) != 0:
            errors.append(f'{cid} disconnect {reason_code}')
    c.on_disconnect = on_disconnect
    return c

def wait_event(event, label, timeout=8):
    if not event.wait(timeout): raise RuntimeError(f'timeout waiting for {label}')

def connect_subscriber(c, state, topic, qos=2):
    state['connected'].clear(); state['subscribed'].clear()
    def on_connect(client, userdata, flags, reason_code, properties):
        value = getattr(reason_code, 'value', reason_code)
        if value != 0: state['errors'].append(f'connect rejected {value}'); return
        state['connected'].set(); client.subscribe(topic, qos=qos)
    def on_subscribe(client, userdata, mid, reason_codes, properties):
        if any(getattr(x, 'value', x) > qos for x in reason_codes): state['errors'].append(f'subscription qos rejected {reason_codes}')
        state['subscribed'].set()
    c.on_connect, c.on_subscribe = on_connect, on_subscribe
    c.connect(HOST, state['port'], 30); c.loop_start()
    wait_event(state['connected'], 'subscriber connect'); wait_event(state['subscribed'], 'SUBACK')

def wait_publish(client, topic, payload, qos, retain=False):
    info = client.publish(topic, payload, qos=qos, retain=retain)
    if info.rc != mqtt.MQTT_ERR_SUCCESS: raise RuntimeError(f'publish rc={info.rc} topic={topic}')
    info.wait_for_publish(timeout=8)
    if not info.is_published(): raise RuntimeError(f'publish timeout topic={topic} qos={qos}')
    return info

def run(seconds, outdir, interval, profile):
    outdir=outdir.resolve(); outdir.mkdir(parents=True, exist_ok=True)
    event_log = outdir / 'events.jsonl'; event_log.write_text('', encoding='utf-8')
    errors=[]; completed=False; stats={'port':free_port(),'errors':errors,'connected':threading.Event(),'subscribed':threading.Event()}
    exe=build_fixture(event_log,profile)
    retained_count=8 if profile=='default' else 4
    inflight={'default':4,'compact':1,'inflight2':2}[profile]
    with open(outdir/'fixture.log','w',encoding='utf-8') as fixturelog:
        ready_path=outdir/'fixture.ready'
        status_path=outdir/'fixture.status'
        if ready_path.exists(): ready_path.unlink()
        if status_path.exists(): status_path.unlink()
        server=subprocess.Popen([str(exe),str(stats['port']),str(seconds+3),str(ready_path.resolve()),str(status_path)],cwd=ROOT,stdout=fixturelog,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            deadline=time.time()+8
            while time.time()<deadline and not ready_path.exists():
                if server.poll() is not None: raise RuntimeError(f'fixture exited early code={server.returncode}')
                time.sleep(.05)
            if not ready_path.exists(): raise RuntimeError('fixture did not signal ready')
            log(event_log,'fixture_listening',host=HOST,port=stats['port'],fixture_pid=server.pid)
            pub0=new_client('paho-seed',errors); seed_connected=threading.Event()
            pub0.on_connect=lambda c,u,f,r,p: seed_connected.set() if getattr(r,'value',r)==0 else errors.append(f'seed rejected {r}')
            pub0.connect(HOST,stats['port'],30); pub0.loop_start()
            wait_event(seed_connected,'seed publisher connect')
            acked=0
            for i in range(retained_count):
                wait_publish(pub0,f'qa/retained/{i:02d}',f'retained-value-{i}'.encode(),2,True); acked+=1
            log(event_log,'retained_seeded',topics=retained_count,publisher_pubcomp_acks=acked)
            pub0.disconnect(); pub0.loop_stop(); time.sleep(.15)

            state={'port':stats['port'],'errors':errors,'connected':threading.Event(),'subscribed':threading.Event(),
                   'mode':'retain','lock':threading.Lock(),'retained':[],'received':collections.Counter(),'payloads':collections.Counter(),'expected':collections.Counter(),'acks':0,'qos':collections.Counter()}
            subscriber=new_client('paho-retained-window',errors,manual_ack=True)
            def on_message(client,userdata,msg):
                payload=msg.payload.decode('ascii','replace')
                with state['lock']:
                    mode=state['mode']
                    if mode in ('retain','retain_autoack'): state['retained'].append((msg.topic,payload,msg.qos,msg.retain,msg.mid))
                    elif mode=='stress' and msg.topic.startswith('qa/live/'):
                        state['received'][payload]+=1; state['qos'][msg.qos]+=1
                if (mode=='stress' and msg.topic.startswith('qa/live/') or mode=='retain_autoack') and msg.qos>0:
                    rc=client.ack(msg.mid,msg.qos)
                    if rc != mqtt.MQTT_ERR_SUCCESS: errors.append(f'manual ack rc={rc} mid={msg.mid}')
                    with state['lock']: state['acks']+=1
            subscriber.on_message=on_message
            connect_subscriber(subscriber,state,'qa/retained/#',2)
            end=time.time()+6
            while time.time()<end:
                with state['lock']: got=len(state['retained'])
                if got>=inflight: break
                time.sleep(.025)
            with state['lock']: first=state['retained'][:]
            if len(first)!=inflight: raise RuntimeError(f'inflight window expected {inflight} initial retained, got {len(first)}')
            time.sleep(.4)
            with state['lock']:
                held=len(state['retained']); to_ack=state['retained'][:]
            if held!=inflight: raise RuntimeError(f'inflight limit should hold at {inflight} before PUBACK/PUBCOMP, got {held}')
            for topic,payload,qos,retain,mid in to_ack:
                if qos>0:
                    rc=subscriber.ack(mid,qos)
                    if rc != mqtt.MQTT_ERR_SUCCESS: raise RuntimeError(f'retained manual ack rc={rc}')
            acked_mids={m[4] for m in to_ack if m[2]>0}
            until=time.time()+8
            while time.time()<until:
                with state['lock']: retained_now=state['retained'][:]
                got=len(retained_now)
                for topic,payload,qos,retain,mid in retained_now:
                    if qos>0 and mid not in acked_mids:
                        rc=subscriber.ack(mid,qos)
                        if rc != mqtt.MQTT_ERR_SUCCESS: raise RuntimeError(f'retained follow-up ack rc={rc}')
                        acked_mids.add(mid)
                if got==retained_count: break
                time.sleep(.025)
            with state['lock']: all_retained=state['retained'][:]
            if len(all_retained)!=retained_count: raise RuntimeError(f'expected {retained_count} retained deliveries after freeing inflight slots, got {len(all_retained)}')
            if any(not x[3] or x[2]!=2 for x in all_retained): raise RuntimeError(f'retained QoS/retain mismatch: {all_retained}')
            retained_ids={p for _,p,_,_,_ in all_retained}
            if retained_ids!={f'retained-value-{i}' for i in range(retained_count)}: raise RuntimeError(f'retained payload mismatch {retained_ids}')
            log(event_log,'retained_window',profile=profile,first_window=inflight,blocked_delivery_count=held,total_received=len(all_retained),qos2_ack_count=retained_count,payloads=sorted(retained_ids))

            # Graceful reconnect with precisely the same ClientId and fresh resubscribe.
            subscriber.disconnect(); subscriber.loop_stop(); time.sleep(.2)
            state['retained'].clear(); state['mode']='retain_autoack'; state['connected']=threading.Event();state['subscribed']=threading.Event()
            subscriber2=new_client('paho-retained-window',errors,manual_ack=True)
            subscriber2.on_message=on_message
            connect_subscriber(subscriber2,state,'qa/retained/#',2)
            until=time.time()+8
            while time.time()<until:
                with state['lock']: got=len(state['retained'])
                if got>=inflight: break
                time.sleep(.025)
            until=time.time()+8
            while time.time()<until:
                with state['lock']: got=len(state['retained'])
                if got==retained_count: break
                time.sleep(.025)
            with state['lock']: reconnect_retained=state['retained'][:]
            if len(reconnect_retained)!=retained_count or {m[1] for m in reconnect_retained}!=retained_ids: raise RuntimeError(f'same ClientId reconnect retained mismatch {reconnect_retained}')
            log(event_log,'same_clientid_reconnect',client_id='paho-retained-window',resubscribe='qa/retained/#',retained_received=len(reconnect_retained),retained_unique=len({m[1] for m in reconnect_retained}))
            # Transition this same authenticated session to the live series.
            state['mode']='stress';state['subscribed']=threading.Event();subscriber2.subscribe('qa/live/#',qos=2);wait_event(state['subscribed'],'live SUBACK')

            # Invalid credentials must be rejected with MQTT CONNACK code 5.
            bad=mqtt.Client(mqtt.CallbackAPIVersion.VERSION2,client_id='paho-bad-auth',protocol=mqtt.MQTTv311)
            bad.username_pw_set('panel-user','wrong-local-test-password')
            rejected=threading.Event();bad_reason=[]
            bad.on_connect=lambda c,u,f,r,p:(bad_reason.append({'value':getattr(r,'value',r),'text':str(r)}),rejected.set())
            bad.connect(HOST,stats['port'],30);bad.loop_start();wait_event(rejected,'bad-auth CONNACK')
            if not bad_reason or 'not authorized' not in bad_reason[0]['text'].lower(): raise RuntimeError(f'bad credentials not rejected as not-authorized: {bad_reason}')
            bad.loop_stop();log(event_log,'bad_auth_rejected',connack=bad_reason[0])

            pub_clients=[]
            for q in (0,1,2):
                pc=new_client(f'paho-pub-q{q}',errors);ready=threading.Event()
                pc.on_connect=lambda c,u,f,r,p,e=ready:(e.set() if getattr(r,'value',r)==0 else errors.append(f'publisher connect {r}'))
                pc.connect(HOST,stats['port'],30);pc.loop_start();wait_event(ready,f'q{q} publisher connect');pub_clients.append(pc)
            run_deadline=time.time()+seconds
            send_counts=collections.Counter();publish_acks=collections.Counter();send_errors=[]
            def publish_worker(q,client):
                topic=f'qa/live/q{q}';seq=0;next_at=time.monotonic()
                while time.time()<run_deadline:
                    payload=f'q{q}:{seq}'.encode();
                    try:
                        info=client.publish(topic,payload,qos=q,retain=False)
                        if info.rc!=mqtt.MQTT_ERR_SUCCESS: raise RuntimeError(f'rc={info.rc}')
                        info.wait_for_publish(timeout=8)
                        if not info.is_published(): raise RuntimeError('publish ack timeout')
                        with state['lock']: state['expected'][payload.decode()]+=1
                        send_counts[q]+=1;publish_acks[q]+=1;seq+=1
                    except Exception as e:
                        send_errors.append(f'q{q} seq{seq}: {e}');break
                    next_at+=interval;delay=next_at-time.monotonic()
                    if delay>0: time.sleep(delay)
            workers=[threading.Thread(target=publish_worker,args=(q,c),daemon=True) for q,c in zip((0,1,2),pub_clients)]
            start=time.monotonic()
            for t in workers:t.start()
            for t in workers:t.join(seconds+15)
            if any(t.is_alive() for t in workers): send_errors.append('publisher worker did not stop')
            actual=time.monotonic()-start
            time.sleep(1.0)
            with state['lock']:
                received=state['received'].copy();expected=state['expected'].copy();received_qos=state['qos'].copy();ack_count=state['acks']
            missing=expected-received;extra=received-expected
            log(event_log,'stress_summary',requested_seconds=seconds,actual_seconds=round(actual,2),interval_seconds=interval,
                sent_by_qos={str(k):send_counts[k] for k in (0,1,2)},publish_acks_by_qos={str(k):publish_acks[k] for k in (0,1,2)},
                profile=profile,received_messages=sum(received.values()),received_by_qos={str(k):received_qos[k] for k in (0,1,2)},
                qos1_qos2_manual_acks=ack_count,expected_unique=len(expected),received_unique=len(received),missing=len(missing),duplicates=sum(v-1 for v in received.values() if v>1),
                unexpected=len(extra),publish_errors=send_errors,client_errors=errors,missing_sample=list(missing.items())[:10],unexpected_sample=list(extra.items())[:10])
            if actual<seconds*.98: raise RuntimeError(f'stress duration shorter than requested: {actual:.2f}s')
            if send_errors or errors or missing or extra: raise RuntimeError('stress had publish, client, missing, or unexpected-message errors')
            if any(publish_acks[q]!=send_counts[q] for q in (0,1,2)): raise RuntimeError('publish ack count mismatch')
            if not send_counts[0] or not send_counts[1] or not send_counts[2]: raise RuntimeError(f'QoS series incomplete {send_counts}')
            if state['expected']!=state['received']: raise RuntimeError('exchange counts mismatch')
            for c in pub_clients:c.disconnect();c.loop_stop()
            subscriber2.disconnect();subscriber2.loop_stop()
            # Allow broker poller to observe client FINs, then capture final engine counters.
            time.sleep(.3)
            completed=True
            log(event_log,'run_result',result='PASS',runtime_seconds=round(actual,2),messages=sum(send_counts.values()),client_ids='subscriber reconnected with same ID; 3 QoS publishers',errors=0,missing=0,unexpected=0)
        finally:
            if server.poll() is None and completed:
                try: server.wait(timeout=8)
                except subprocess.TimeoutExpired: server.terminate(); server.wait(timeout=3)
            elif server.poll() is None:
                server.terminate()
                try: server.wait(timeout=3)
                except subprocess.TimeoutExpired: server.kill();server.wait()
            if status_path.exists(): log(event_log,'fixture_final_snapshot',snapshot=status_path.read_text(encoding='utf-8',errors='replace').strip())
    fixture_output=(outdir/'fixture.log').read_text(encoding='utf-8',errors='replace')
    print('FIXTURE:',fixture_output.strip(),flush=True)
    if 'live_delivery_drops=0' not in fixture_output: raise RuntimeError(f'broker reported delivery drops / missing fixture stats: {fixture_output}')
    (outdir/'report.json').write_text(json.dumps({'result':'PASS','seconds_requested':seconds,'event_log':'events.jsonl','fixture_log':'fixture.log','fixture_summary':fixture_output.strip()},indent=2),encoding='utf-8')

if __name__=='__main__':
    ap=argparse.ArgumentParser(description='Paho loopback stress of the dev.29 broker engine; no external network')
    ap.add_argument('--seconds',type=int,default=180,help='test duration; default 180 s, short rerun e.g. 15')
    ap.add_argument('--interval',type=float,default=.04,help='per-QoS publisher spacing in seconds')
    ap.add_argument('--profile',choices=('default','compact','inflight2'),default='default',help='default=4/8/8/256/4; compact=4/8/4/256/1; inflight2=4/8/4/256/2')
    ap.add_argument('--out',type=pathlib.Path,default=ROOT/'run',help='output directory, must be inside mqtt')
    args=ap.parse_args()
    if args.seconds<5: ap.error('--seconds must be >= 5')
    if args.out.resolve().parent != ROOT.resolve() and ROOT.resolve() not in args.out.resolve().parents: ap.error('--out must stay under mqtt')
    try: run(args.seconds,args.out,args.interval,args.profile)
    except Exception as exc:
        try:
            args.out.resolve().relative_to(ROOT.resolve())
            out_inside_root=True
        except ValueError:
            out_inside_root=False
        if out_inside_root:
            args.out.resolve().mkdir(parents=True,exist_ok=True)
            failure={'result':'FAIL','profile':args.profile,'seconds_requested':args.seconds,'error':str(exc),'event_log':'events.jsonl'}
            (args.out.resolve()/'report.json').write_text(json.dumps(failure,indent=2),encoding='utf-8')
            if (args.out.resolve()/'events.jsonl').exists(): log(args.out.resolve()/'events.jsonl','run_result',result='FAIL',error=str(exc))
        print(f'FAIL: {exc}',file=sys.stderr,flush=True);sys.exit(1)





