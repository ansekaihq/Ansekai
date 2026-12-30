#!/usr/bin/env bash
# Makes what the addresses of games need in Amazon SES, and a key that can do nothing else. Run it in AWS CloudShell of the account, signed in as an admin:
#
#   bash ses.sh ansekai.games               the domain, in eu-central-1
#   bash ses.sh ansekai.games eu-west-1     another region
#   bash ses.sh ansekai.games eu-central-1 --new-key     a new key for the same user, delete the old one in the console afterwards
#
# Running it again repairs what is missing and changes nothing that is right. At the end it prints the lines for /etc/ansekai/ansekai.env of the main server
set -euo pipefail

DOMAIN=${1:-}
REGION=${2:-eu-central-1}
NEW_KEY=${3:-}
NAME=ansekai-games

if ! [[ $DOMAIN =~ ^([a-z0-9]([a-z0-9-]*[a-z0-9])?\.)+[a-z]{2,}$ ]] || ! [[ $REGION =~ ^[a-z]{2}(-[a-z]+)+-[0-9]$ ]] || [[ -n $NEW_KEY && $NEW_KEY != --new-key ]]; then
    echo "bash ses.sh your.domain [region] [--new-key]" >&2
    exit 1
fi

export AWS_REGION=$REGION AWS_DEFAULT_REGION=$REGION AWS_PAGER="" # CloudShell sets the first one to the region of the console
ACCOUNT=$(aws sts get-caller-identity --query Account --output text)
SET_ARN=arn:aws:ses:$REGION:$ACCOUNT:configuration-set/$NAME
IDENTITY_ARN=arn:aws:ses:$REGION:$ACCOUNT:identity/$DOMAIN
TOPIC_ARN=arn:aws:sns:$REGION:$ACCOUNT:$NAME
QUEUE_ARN=arn:aws:sqs:$REGION:$ACCOUNT:$NAME
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

say() { printf '\n== %s\n' "$1"; }

say "The domain $DOMAIN in $REGION"
if ! aws sesv2 get-email-identity --email-identity "$DOMAIN" > "$work/identity.json" 2> "$work/error"; then
    grep -q NotFoundException "$work/error" || { cat "$work/error" >&2; exit 1; }
    aws sesv2 create-email-identity --email-identity "$DOMAIN" > /dev/null
fi

if [[ $(aws sesv2 get-email-identity --email-identity "$DOMAIN" --query MailFromAttributes.MailFromDomain --output text) == None ]]; then
    aws sesv2 put-email-identity-mail-from-attributes --email-identity "$DOMAIN" --mail-from-domain "mail.$DOMAIN" --behavior-on-mx-failure USE_DEFAULT_VALUE
fi

read -r DKIM FROM_DOMAIN FROM_STATE < <(aws sesv2 get-email-identity --email-identity "$DOMAIN" --query '[DkimAttributes.Status, MailFromAttributes.MailFromDomain, MailFromAttributes.MailFromDomainStatus]' --output text)
echo "DKIM $DKIM, sender domain $FROM_DOMAIN $FROM_STATE"

if [[ $DKIM != SUCCESS || $FROM_STATE != SUCCESS ]]; then
    echo "Put these into the DNS of $DOMAIN, Amazon looks for them by itself:"
    for token in $(aws sesv2 get-email-identity --email-identity "$DOMAIN" --query 'DkimAttributes.Tokens' --output text); do
        echo "  CNAME  $token._domainkey.$DOMAIN  $token.dkim.amazonses.com"
    done
    echo "  MX     $FROM_DOMAIN  10 feedback-smtp.$REGION.amazonses.com"
    echo "  TXT    $FROM_DOMAIN  \"v=spf1 include:amazonses.com ~all\""
    echo "  TXT    _dmarc.$DOMAIN  \"v=DMARC1; p=none\""
fi

say "The configuration set"
if ! aws sesv2 get-configuration-set --configuration-set-name "$NAME" > /dev/null 2> "$work/error"; then
    grep -q NotFoundException "$work/error" || { cat "$work/error" >&2; exit 1; }
    aws sesv2 create-configuration-set --configuration-set-name "$NAME"
fi
# The server keeps its own list of mailboxes that came back, one of Amazon beside it would swallow codes in silence
aws sesv2 put-configuration-set-suppression-options --cli-input-json "{\"ConfigurationSetName\": \"$NAME\", \"SuppressedReasons\": []}"
aws sesv2 put-configuration-set-sending-options --configuration-set-name "$NAME" --sending-enabled

say "The topic and the queue that tell what became of a mail"
aws sns create-topic --name "$NAME" > /dev/null
aws sns set-topic-attributes --topic-arn "$TOPIC_ARN" --attribute-name Policy --attribute-value "{\"Version\": \"2012-10-17\", \"Statement\": [{\"Effect\": \"Allow\", \"Principal\": {\"Service\": \"ses.amazonaws.com\"}, \"Action\": \"sns:Publish\", \"Resource\": \"$TOPIC_ARN\", \"Condition\": {\"StringEquals\": {\"AWS:SourceAccount\": \"$ACCOUNT\", \"AWS:SourceArn\": \"$SET_ARN\"}}}]}"

aws sqs get-queue-url --queue-name "$NAME" > /dev/null 2>&1 || aws sqs create-queue --queue-name "$NAME" > /dev/null
QUEUE_URL=$(aws sqs get-queue-url --queue-name "$NAME" --query QueueUrl --output text)
python3 - "$QUEUE_ARN" "$TOPIC_ARN" > "$work/queue.json" <<'PY'
import json, sys

queue, topic = sys.argv[1:]
policy = {"Version": "2012-10-17", "Statement": [{"Effect": "Allow", "Principal": {"Service": "sns.amazonaws.com"}, "Action": "sqs:SendMessage", "Resource": queue, "Condition": {"ArnEquals": {"aws:SourceArn": topic}}}]}
print(json.dumps({"MessageRetentionPeriod": "1209600", "VisibilityTimeout": "60", "Policy": json.dumps(policy)}))
PY
aws sqs set-queue-attributes --queue-url "$QUEUE_URL" --attributes "file://$work/queue.json"
SUBSCRIPTION=$(aws sns subscribe --topic-arn "$TOPIC_ARN" --protocol sqs --notification-endpoint "$QUEUE_ARN" --return-subscription-arn --query SubscriptionArn --output text)
aws sns set-subscription-attributes --subscription-arn "$SUBSCRIPTION" --attribute-name RawMessageDelivery --attribute-value true

events="{\"Enabled\": true, \"MatchingEventTypes\": [\"BOUNCE\", \"COMPLAINT\", \"REJECT\"], \"SnsDestination\": {\"TopicArn\": \"$TOPIC_ARN\"}}"
if [[ $(aws sesv2 get-configuration-set-event-destinations --configuration-set-name "$NAME" --query "length(not_null(EventDestinations[?Name=='$NAME'], ''))" --output text) == 0 ]]; then
    aws sesv2 create-configuration-set-event-destination --configuration-set-name "$NAME" --event-destination-name "$NAME" --event-destination "$events"
else
    aws sesv2 update-configuration-set-event-destination --configuration-set-name "$NAME" --event-destination-name "$NAME" --event-destination "$events"
fi

say "The user of the server, with these rights and no others"
aws iam get-user --user-name "$NAME" > /dev/null 2>&1 || aws iam create-user --user-name "$NAME" > /dev/null
cat > "$work/rights.json" <<JSON
{
  "Version": "2012-10-17",
  "Statement": [
    {"Effect": "Allow", "Action": ["ses:SendEmail", "ses:SendRawEmail"], "Resource": ["$IDENTITY_ARN", "$SET_ARN", "arn:aws:ses:$REGION:$ACCOUNT:tenant/*"]},
    {"Effect": "Allow", "Action": ["ses:CreateTenant", "ses:GetTenant"], "Resource": "arn:aws:ses:$REGION:$ACCOUNT:tenant/*"},
    {"Effect": "Allow", "Action": "ses:CreateTenantResourceAssociation", "Resource": ["arn:aws:ses:$REGION:$ACCOUNT:tenant/*", "$IDENTITY_ARN", "$SET_ARN"]},
    {"Effect": "Allow", "Action": "ses:GetEmailIdentity", "Resource": "$IDENTITY_ARN"},
    {"Effect": "Allow", "Action": "ses:GetAccount", "Resource": "*"},
    {"Effect": "Allow", "Action": ["sqs:ReceiveMessage", "sqs:DeleteMessage"], "Resource": "$QUEUE_ARN"}
  ]
}
JSON
aws iam put-user-policy --user-name "$NAME" --policy-name "$NAME-$REGION-$DOMAIN" --policy-document "file://$work/rights.json"

KEYS=$(aws iam list-access-keys --user-name "$NAME" --query 'length(AccessKeyMetadata)' --output text)
KEY_ID="the one you have, or run this again with --new-key"
SECRET=$KEY_ID
if [[ $KEYS == 0 || $NEW_KEY == --new-key ]]; then
    read -r KEY_ID SECRET < <(aws iam create-access-key --user-name "$NAME" --query 'AccessKey.[AccessKeyId, SecretAccessKey]' --output text)
fi

say "What Amazon lets you send"
aws sesv2 get-account --query '{"production access": ProductionAccessEnabled, "a day": SendQuota.Max24HourSend, "a second": SendQuota.MaxSendRate, "standing": EnforcementStatus}' --output table

say "Put these lines into /etc/ansekai/ansekai.env of the MAIN server, on no node, and restart it: systemctl restart ansekai-backend"
cat <<LINES
ANSEKAI_SES_REGION=$REGION
ANSEKAI_SES_KEY_ID=$KEY_ID
ANSEKAI_SES_SECRET=$SECRET
ANSEKAI_SES_DOMAIN=$DOMAIN
ANSEKAI_SES_SET=$NAME
ANSEKAI_SES_QUEUE=$QUEUE_URL
LINES
echo
echo "The secret is shown this once. Then open the page Mail of the admin side and press Check now."
