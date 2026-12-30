"""An Amazon of the tests: SES with its tenants and the queue that tells what became of the mails. It checks every signature like the real one."""
import base64
import email
import email.policy
import hashlib
import hmac
import http.server
import json
import threading
import time

from harness import PORT

AMAZON_PORT = PORT + 49
KEY, SECRET, REGION, DOMAIN, SET = "AKIDTESTSTESTS", "a secret of the tests/+", "eu-central-1", "games.example", "ansekai-games"
QUEUE = f"https://sqs.{REGION}.amazonaws.com/123456789012/ansekai-games"
ENVIRONMENT = {"ANSEKAI_SES_REGION": REGION, "ANSEKAI_SES_KEY_ID": KEY, "ANSEKAI_SES_SECRET": SECRET, "ANSEKAI_SES_DOMAIN": DOMAIN, "ANSEKAI_SES_SET": SET, "ANSEKAI_SES_QUEUE": QUEUE,
               "ANSEKAI_SES_URL": f"http://127.0.0.1:{AMAZON_PORT}"}

# What it knows: the mails it took, tenants with what belongs to them, and events that wait. "answer" is what the next mails hear in place of a yes, "after" what
# they hear although it took them, "off" are the tenants it stopped, "halfway" is how often it refuses to give a tenant what belongs to it
amazon = {"mails": [], "tenants": {}, "events": [], "taken": {}, "answer": None, "slow": 0, "calls": [], "wrong": [], "most": 50000, "rate": 100, "sent": 0, "standing": "HEALTHY", "queue": True, "simulate": True, "domain": "SUCCESS", "off": set(), "after": None, "halfway": 0}
lock = threading.Lock()


def signed(handler, body):
    """The signature made again from the call, None is right and a text says what isn't."""
    given = handler.headers.get("Authorization", "")
    if not given.startswith("AWS4-HMAC-SHA256 Credential="):
        return "no signature"
    parts = dict(part.strip().split("=", 1) for part in given.removeprefix("AWS4-HMAC-SHA256 ").split(","))
    key, day, region, service, _ = parts["Credential"].split("/")
    host = {"ses": f"email.{REGION}.amazonaws.com", "sqs": f"sqs.{REGION}.amazonaws.com"}[service]
    stamp = handler.headers["X-Amz-Date"]
    if key != KEY or region != REGION or not stamp.startswith(day):
        return f"a key of somebody else: {key} {region}"
    if abs(time.time() - time.mktime(time.strptime(stamp, "%Y%m%dT%H%M%SZ")) + time.timezone) > 300:
        return "an old signature"
    names = parts["SignedHeaders"].split(";")
    lines = "".join(f"{name}:{host if name == 'host' else handler.headers[name]}\n" for name in names)
    canonical = f"{handler.command}\n{handler.path}\n\n{lines}\n{parts['SignedHeaders']}\n{hashlib.sha256(body).hexdigest()}"
    text = f"AWS4-HMAC-SHA256\n{stamp}\n{day}/{region}/{service}/aws4_request\n{hashlib.sha256(canonical.encode()).hexdigest()}"
    secret = f"AWS4{SECRET}".encode()
    for step in (day, region, service, "aws4_request"):
        secret = hmac.new(secret, step.encode(), hashlib.sha256).digest()
    return None if hmac.new(secret, text.encode(), hashlib.sha256).hexdigest() == parts["Signature"] else "a wrong signature"


class FakeAmazon(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def answer(self, status, body, error=None):
        body = json.dumps(body).encode()
        self.send_response(status)
        if error:
            self.send_header("x-amzn-ErrorType", error)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    # The queue names an error in the body, everything about mails only in a header
    def refuse(self, status, name, words):
        self.answer(status, {"__type": name, "message": words}) if self.path == "/" else self.answer(status, {"message": words}, name)

    def handle_call(self):
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0))
        wrong = signed(self, body)
        amazon["calls"].append(self.headers.get("X-Amz-Target") or f"{self.command} {self.path}")
        if wrong:
            amazon["wrong"].append(wrong)
            return self.refuse(403, "SignatureDoesNotMatch", wrong)
        asked = json.loads(body) if body else {}
        if self.path == "/":
            return self.queue(self.headers["X-Amz-Target"].removeprefix("AmazonSQS."), asked)
        if self.path == "/v2/email/account":
            return self.answer(200, {"SendQuota": {"Max24HourSend": amazon["most"], "MaxSendRate": amazon["rate"], "SentLast24Hours": amazon["sent"]}, "EnforcementStatus": amazon["standing"],
                                     "ProductionAccessEnabled": True, "SendingEnabled": True})
        if self.path == "/v2/email/outbound-emails":
            return self.mail(asked)
        if self.path == f"/v2/email/identities/{DOMAIN}":
            return self.answer(200, {"VerifiedForSendingStatus": True, "DkimAttributes": {"Status": amazon["domain"]}, "MailFromAttributes": {"MailFromDomainStatus": "SUCCESS"}})
        return self.tenant(self.path.removeprefix("/v2/email/tenants"), asked)

    def queue(self, action, asked):
        if not amazon["queue"] or asked.get("QueueUrl") != QUEUE:
            return self.refuse(400, "com.amazonaws.sqs#QueueDoesNotExist", "The specified queue does not exist.")
        if action == "DeleteMessage":
            amazon["taken"].pop(asked["ReceiptHandle"], None)
            return self.answer(200, {})
        until = time.time() + asked.get("WaitTimeSeconds", 0)
        while not amazon["events"] and time.time() < until:
            time.sleep(0.05)
        with lock:
            found = [amazon["events"].pop(0) for _ in range(min(len(amazon["events"]), asked["MaxNumberOfMessages"]))]
        messages = []
        for event in found:
            receipt = f"receipt-{len(amazon['taken'])}-{time.time_ns()}"
            amazon["taken"][receipt] = event
            messages.append({"MessageId": receipt, "ReceiptHandle": receipt, "Body": json.dumps(event)})
        self.answer(200, {"Messages": messages} if messages else {})

    def tenant(self, path, asked):
        name = asked.get("TenantName")
        arn = f"arn:aws:ses:{REGION}:123456789012:tenant/{name}/tn-1"
        if path == "":
            if name in amazon["tenants"]:
                return self.refuse(400, "AlreadyExistsException", f"Tenant {name} already exists.")
            amazon["tenants"][name] = {"resources": [], "suppression": asked.get("SuppressionAttributes")}
            return self.answer(200, {"TenantName": name, "TenantId": "tn-1", "TenantArn": arn})
        if name not in amazon["tenants"]:
            return self.refuse(404, "NotFoundException", f"Tenant {name} not found.")
        if path == "/get":
            return self.answer(200, {"Tenant": {"TenantName": name, "TenantId": "tn-1", "TenantArn": arn, "SendingStatus": "DISABLED" if name in amazon["off"] else "ENABLED"}})
        if path == "/resources" and amazon["halfway"]:
            amazon["halfway"] -= 1
            return self.refuse(404, "NotFoundException", f"Tenant {name} not found.")
        if path == "/resources":
            if asked["ResourceArn"] in amazon["tenants"][name]["resources"]:
                return self.refuse(400, "AlreadyExistsException", "Resource already associated.")
            amazon["tenants"][name]["resources"].append(asked["ResourceArn"])
            return self.answer(200, {})
        self.refuse(404, "NotFoundException", self.path)

    def mail(self, asked):
        time.sleep(amazon["slow"])
        if amazon["answer"]:
            return self.refuse(*amazon["answer"])
        if asked.get("TenantName") in amazon["off"]:
            return self.refuse(400, "MessageRejected", "Sending is paused.")
        tenant = amazon["tenants"].get(asked.get("TenantName"))
        needed = {f"arn:aws:ses:{REGION}:123456789012:identity/{DOMAIN}", f"arn:aws:ses:{REGION}:123456789012:configuration-set/{SET}"}
        if tenant is None or not needed <= set(tenant["resources"]) or asked.get("ConfigurationSetName") != SET:
            return self.refuse(400, "BadRequestException", "The tenant isn't associated with the configuration set or the identity.")
        if not asked["FromEmailAddress"].endswith(f"@{DOMAIN}"):
            return self.refuse(400, "MessageRejected", "Email address is not verified.")
        with lock:
            number = f"0100-{len(amazon['mails']):06d}"
            message = email.message_from_bytes(base64.b64decode(asked["Content"]["Raw"]["Data"]), policy=email.policy.default)
            to = asked["Destination"]["ToAddresses"][0]
            amazon["mails"].append({"id": number, "from": asked["FromEmailAddress"], "to": to, "tenant": asked["TenantName"], "tags": {tag["Name"]: tag["Value"] for tag in asked["EmailTags"]},
                                    "message": message, "at": time.time()})
        if to.endswith("@simulator.amazonses.com") and amazon["simulate"]:
            happened(amazon["mails"][-1], to.split("@")[0].title())
        if amazon["after"]:
            return self.refuse(*amazon["after"])
        self.answer(200, {"MessageId": number})

    def do_GET(self):
        self.handle_call()

    def do_POST(self):
        self.handle_call()

    def log_message(self, *args):
        pass


def happened(mail, type, **more):
    """Something became of a mail, the queue tells it. The tags of the mail come along, like in the real one."""
    detail = {"Bounce": {"bounce": {"bounceType": "Permanent", "bounceSubType": "General", "bouncedRecipients": [{"emailAddress": mail["to"], "status": "5.1.1"}], **more}},
              "Complaint": {"complaint": {"complaintFeedbackType": "abuse", "complainedRecipients": [{"emailAddress": mail["to"]}], **more}}}[type]
    amazon["events"].append({"eventType": type, **detail, "mail": {"messageId": mail["id"], "tags": {"ses:configuration-set": [SET], **{name: [value] for name, value in mail["tags"].items()}}}})


def mails_to(address, kind=None):
    return [mail for mail in amazon["mails"] if mail["to"] == address and (kind is None or mail["tags"]["kind"] == kind)]


def text_of(mail):
    return mail["message"].get_body(preferencelist=("plain",)).get_content()


def start_amazon():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", AMAZON_PORT), FakeAmazon)
    threading.Thread(target=server.serve_forever, daemon=True).start()
